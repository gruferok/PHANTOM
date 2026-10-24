package app.phantom.auto

import app.phantom.coreapi.SpeedResult
import app.phantom.coreapi.Verdict
import app.phantom.coreapi.auto.AutoModeConfig
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock

/** [AutoRuntime.start] found nothing to run; the reasons went out as [AutoEvent.NoneQualified] or [AutoEvent.CheckBroken]. */
class AutoStartException(message: String, val event: AutoEvent?) : Exception(message)

/**
 * An auto mode while the VPN runs (spec 6.3): select and start, recheck the current server every
 * `recheckMinutes` (`failuresToSwitch` failures in a row → the first reserve entry that passes a
 * quick check, the reserve used up → a full select), reselect every `reselectMinutes` and on
 * demand (network change, «пересобрать сейчас»), switching only for a winner better by more than
 * 20 %. `unknown` on the current server is no failure: three in a row report the check as broken
 * once, a pass reports it recovered once. Timers run in [scope] only between [start] and [stop].
 *
 * [load] is called for every select and recheck, so edits to the mode, its sources and checks
 * apply at the next cycle. A required check that no longer exists stops the mode from selecting
 * (never a run with fewer checks). [record] gets what each probe measured, to be stored.
 */
class AutoRuntime(
    private val selector: Selector,
    private val switcher: Switcher,
    private val load: suspend () -> AutoInput,
    private val scope: CoroutineScope,
    private val clock: () -> Long,
    private val record: suspend (List<ProbeRecord>) -> Unit = {},
    private val errors: (Throwable) -> Unit = {},
) {
    private val mutableState = MutableStateFlow(AutoState())
    val state: StateFlow<AutoState> = mutableState.asStateFlow()

    private val mutableEvents = MutableSharedFlow<AutoEvent>(extraBufferCapacity = EVENT_BUFFER)
    val events: SharedFlow<AutoEvent> = mutableEvents.asSharedFlow()

    private val lock = Mutex()
    private var timers: List<Job> = emptyList()
    @Volatile
    private var running = false

    /** Set by [stop] for good: a start still selecting then neither starts the VPN nor its timers. */
    @Volatile
    private var stopped = false

    private val mutableBusy = MutableStateFlow(false)

    /** True while a recheck, reselect or «next» is moving the VPN: a failed restart in between is not the end of it. */
    val busy: StateFlow<Boolean> = mutableBusy.asStateFlow()

    private var current: Long? = null
    private var reserve: List<Long> = emptyList()
    private var rejected: Map<Long, RejectReason> = emptyMap()
    private var failures = 0
    private val unknownStreak = mutableMapOf<String, Int>()
    private val reportedBroken = mutableSetOf<String>()
    private var refusedFor: Long? = null

    /** Select → start with the winner; a failure when nothing qualifies (the reasons are in [events]). */
    suspend fun start(): Result<Unit> = lock.withLock {
        val input = load()
        refusal(input)?.let { return@withLock Result.failure(AutoStartException(it, AutoEvent.NoneQualified(rejected))) }
        val outcome = selector.select(input.mode, input.candidates, input.checks)
        if (stopped) return@withLock Result.failure(AutoStartException(STOPPED, null))
        when (outcome) {
            is SelectOutcome.Picked -> {
                recordSelect(input, outcome)
                val started = switcher.startWith(outcome.winner.candidate.serverId)
                if (started.isFailure) return@withLock started
                // Stopped while the VPN was starting: the caller stops it again; no timers for a stopped mode.
                if (stopped) return@withLock Result.failure(AutoStartException(STOPPED, null))
                current = outcome.winner.candidate.serverId
                reserve = outcome.reserve.map { it.candidate.serverId }
                rejected = input.unusable + outcome.rejected
                failures = 0
                running = true
                startTimers(input.mode)
                publish()
                Result.success(Unit)
            }
            is SelectOutcome.NoneQualified -> {
                rejected = input.unusable + outcome.rejected
                publish()
                val event = AutoEvent.NoneQualified(rejected)
                emit(event)
                Result.failure(AutoStartException("none qualified", event))
            }
            is SelectOutcome.CheckBroken -> {
                rejected = input.unusable + outcome.rejected
                publish()
                val event = AutoEvent.CheckBroken(outcome.checkName)
                emit(event)
                Result.failure(AutoStartException("check «${outcome.checkName}» is broken", event))
            }
        }
    }

    fun stop() {
        stopped = true
        running = false
        timers.forEach { it.cancel() }
        timers = emptyList()
        mutableState.value = mutableState.value.copy(running = false, nextRecheckAt = null, nextReselectAt = null)
    }

    /** One recheck of the current server. */
    suspend fun recheckNow() = operation {
        val from = current ?: return@operation
        val input = load()
        if (refusal(input) != null) return@operation
        val candidate = input.candidates.firstOrNull { it.serverId == from }
        val reason: RejectReason = if (candidate == null) {
            // Gone from the mode's sources: no point in waiting for more failures.
            failures = input.mode.failuresToSwitch
            RejectReason.Unreachable
        } else {
            val result = selector.recheck(input.mode, candidate, input.checks)
            record(listOf(ProbeRecord(from, clock(), result.latencyMs, result.freshExit, result.speed, result.checks)))
            trackChecks(input.checks, result.checks)
            val failed = result.reason ?: run { failures = 0; return@operation }
            // Unknown is the check's fault, not the server's (spec 6.3).
            if (failed is RejectReason.Check && failed.verdict == Verdict.UNKNOWN) return@operation
            failures++
            failed
        }
        if (failures < input.mode.failuresToSwitch) return@operation
        failover(input, "recheck: ${reason.describe()} ×$failures")
    }

    /** A background select; switches only to a winner clearly better than the current server. */
    suspend fun reselectNow(reason: String) = operation {
        val input = load()
        if (refusal(input) != null) return@operation
        when (val outcome = selector.select(input.mode, input.candidates, input.checks)) {
            is SelectOutcome.Picked -> {
                recordSelect(input, outcome)
                checksAnswered(input)
                rejected = input.unusable + outcome.rejected
                val ranked = listOf(outcome.winner) + outcome.reserve
                val winner = outcome.winner.candidate.serverId
                val onCurrent = ranked.firstOrNull { it.candidate.serverId == current }
                val switch = winner != current && (onCurrent == null || clearlyBetter(input.mode, outcome.winner, onCurrent))
                if (switch && switchTo(winner, "reselect: $reason")) {
                    reserve = ranked.map { it.candidate.serverId }.filter { it != winner }
                } else {
                    reserve = ranked.map { it.candidate.serverId }.filter { it != current }
                }
                publish()
                emit(AutoEvent.Reselected(winner, switch && current == winner))
            }
            is SelectOutcome.NoneQualified -> {
                rejected = input.unusable + outcome.rejected
                publish()
                emit(AutoEvent.NoneQualified(rejected))
            }
            is SelectOutcome.CheckBroken -> brokenBySelect(outcome.checkName)
        }
    }

    /** «Следующий сервер»: the first reserve entry that passes a quick check, else a select without the current one. */
    suspend fun next(reason: String) = operation {
        if (current == null) return@operation
        val input = load()
        if (refusal(input) != null) return@operation
        failover(input, "next: $reason", keepPrevious = true)
    }

    /**
     * Moves off the current server: through the reserve, then a full select. Called under [lock].
     * [keepPrevious]: the server left behind still works (the «next» button) and goes to the end of the reserve.
     */
    private suspend fun failover(input: AutoInput, reason: String, keepPrevious: Boolean = false) {
        val previous = current
        val byId = input.candidates.associateBy { it.serverId }
        val newRejected = rejected.toMutableMap()
        while (reserve.isNotEmpty()) {
            val id = reserve.first()
            reserve = reserve.drop(1)
            val candidate = byId[id] ?: continue
            val failed = selector.quickCheck(input.mode, candidate, input.checks)
            if (failed != null) {
                newRejected[id] = failed
                continue
            }
            if (switchTo(id, reason)) {
                if (keepPrevious && previous != null) reserve = reserve + previous
                rejected = newRejected
                publish()
                return
            }
        }
        rejected = newRejected
        // The reserve is used up: a full select, the current server included only as a last resort.
        when (val outcome = selector.select(input.mode, input.candidates, input.checks)) {
            is SelectOutcome.Picked -> {
                recordSelect(input, outcome)
                checksAnswered(input)
                rejected = input.unusable + outcome.rejected
                val ranked = (listOf(outcome.winner) + outcome.reserve).map { it.candidate.serverId }
                val target = ranked.filter { it != current }.firstOrNull { switchTo(it, reason) }
                reserve = ranked.filter { it != (target ?: current) }
            }
            is SelectOutcome.NoneQualified -> {
                rejected = input.unusable + outcome.rejected
                emit(AutoEvent.NoneQualified(rejected))
            }
            is SelectOutcome.CheckBroken -> brokenBySelect(outcome.checkName)
        }
        publish()
    }

    /**
     * Moves the VPN to [id]. A hot switch while the VPN is up; once a failed switch has left it down
     * (the controller's restart failed), a start — so a dead reserve entry does not end the VPN.
     */
    private suspend fun switchTo(id: Long, reason: String): Boolean {
        if (!running) return false
        val moved = if (switcher.vpnUp()) switcher.switchTo(id, reason) else switcher.startWith(id)
        if (moved.isFailure) return false
        val from = current
        current = id
        failures = 0
        emit(AutoEvent.Switched(from, id, reason))
        return true
    }

    /** Latency: lower by more than 20 %; speed: download faster by more than 20 % (latency when either is unmeasured). */
    private fun clearlyBetter(mode: AutoModeConfig, winner: Ranked, onCurrent: Ranked): Boolean {
        val winnerSpeed = winner.speed?.dlBps
        val runningSpeed = onCurrent.speed?.dlBps
        if (mode.sortBy == SORT_SPEED && winnerSpeed != null && runningSpeed != null) {
            return winnerSpeed > runningSpeed * (1 + MARGIN)
        }
        return winner.latencyMs < onCurrent.latencyMs * (1 - MARGIN)
    }

    /** Runs a recheck, reselect or «next» under the lock, only while the mode runs; [busy] meanwhile. */
    private suspend fun operation(block: suspend () -> Unit) = lock.withLock {
        if (!running) return@withLock
        mutableBusy.value = true
        try {
            block()
        } finally {
            mutableBusy.value = false
        }
    }

    /** A select found the check broken: reported once per episode, like the rechecks do. */
    private fun brokenBySelect(name: String) {
        if (reportedBroken.add(name)) emit(AutoEvent.CheckBroken(name))
    }

    /** A select that got past the checks: the ones reported broken answer again. */
    private fun checksAnswered(input: AutoInput) {
        for (check in input.checks) {
            val name = check.spec.name
            unknownStreak.remove(name)
            if (reportedBroken.remove(name)) emit(AutoEvent.CheckRecovered(name))
        }
    }

    /** Broken after [BROKEN_AFTER] unknowns in a row on the current server, recovered at the next answer. */
    private fun trackChecks(checks: List<NamedCheck>, verdicts: Map<Long, Verdict>) {
        for (check in checks) {
            val verdict = verdicts[check.id] ?: continue
            val name = check.spec.name
            if (verdict == Verdict.UNKNOWN) {
                val streak = (unknownStreak[name] ?: 0) + 1
                unknownStreak[name] = streak
                if (streak >= BROKEN_AFTER && reportedBroken.add(name)) emit(AutoEvent.CheckBroken(name))
            } else {
                unknownStreak.remove(name)
                if (reportedBroken.remove(name)) emit(AutoEvent.CheckRecovered(name))
            }
        }
    }

    /** Non-null when the mode must not select: a required check was deleted. Reported once per deleted check. */
    private fun refusal(input: AutoInput): String? {
        val known = input.checks.map { it.id }.toSet()
        val missing = input.mode.requiredCheckIds.firstOrNull { it !in known }
        if (missing == null) { refusedFor = null; return null }
        if (missing == refusedFor) return "required check $missing no longer exists"
        refusedFor = missing
        val reason = RejectReason.CheckDeleted(missing)
        rejected = input.unusable + input.candidates.associate { it.serverId to reason }
        publish()
        emit(AutoEvent.NoneQualified(rejected))
        return "required check $missing no longer exists"
    }

    private suspend fun recordSelect(input: AutoInput, outcome: SelectOutcome.Picked) {
        val now = clock()
        val idByName = input.checks.associate { it.spec.name to it.id }
        val allOk = input.checks.associate { it.id to Verdict.OK }
        val records = linkedMapOf<Long, ProbeRecord>()
        for (r in listOf(outcome.winner) + outcome.reserve) {
            val id = r.candidate.serverId
            records[id] = ProbeRecord(id, now, r.latencyMs, outcome.newExits[id], r.speed, allOk)
        }
        for ((id, reason) in outcome.rejected) {
            val base = ProbeRecord(id, now, exit = outcome.newExits[id])
            records[id] = when (reason) {
                is RejectReason.Latency -> base.copy(latencyMs = reason.ms)
                is RejectReason.Check -> idByName[reason.checkName]?.let { base.copy(checks = mapOf(it to reason.verdict)) } ?: base
                is RejectReason.Speed -> base.copy(speed = SpeedResult(bytesPerSecond(reason.dlMbps), bytesPerSecond(reason.ulMbps)))
                else -> base
            }
        }
        for (id in outcome.newExits.keys) if (id !in records) records[id] = ProbeRecord(id, now, exit = outcome.newExits[id])
        val useful = records.values.filter { it.latencyMs != null || it.exit != null || it.speed != null || it.checks.isNotEmpty() }
        if (useful.isNotEmpty()) record(useful)
    }

    private fun startTimers(mode: AutoModeConfig) {
        timers.forEach { it.cancel() }
        timers = listOfNotNull(
            timer(mode.recheckMinutes, { mutableState.value = mutableState.value.copy(nextRecheckAt = it) }) { recheckNow() },
            timer(mode.reselectMinutes, { mutableState.value = mutableState.value.copy(nextReselectAt = it) }) { reselectNow("timer") },
        )
    }

    private fun timer(minutes: Int, next: (Long) -> Unit, block: suspend () -> Unit): Job? {
        if (minutes <= 0) return null
        val period = minutes * MINUTE_MS
        return scope.launch {
            while (isActive) {
                next(clock() + period)
                delay(period)
                try {
                    block()
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    // A deleted mode, a failing database: reported, and the timer goes on.
                    errors(e)
                }
            }
        }
    }

    private fun publish() {
        mutableState.value = mutableState.value.copy(
            running = running,
            current = current,
            reserve = reserve,
            rejected = rejected,
        )
    }

    private fun emit(event: AutoEvent) {
        mutableEvents.tryEmit(event)
    }

    private companion object {
        const val SORT_SPEED = "speed"
        const val STOPPED = "stopped"
        const val MARGIN = 0.2
        const val BROKEN_AFTER = 3
        const val MINUTE_MS = 60_000L
        const val EVENT_BUFFER = 64

        fun bytesPerSecond(mbps: Double): Long = (mbps * 1_000_000 / 8).toLong()
    }
}
