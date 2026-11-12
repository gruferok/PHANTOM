package app.phantom.auto

import app.phantom.checks.BrokenCheckDetector
import app.phantom.checks.CheckRunner
import app.phantom.checks.CheckTarget
import app.phantom.coreapi.CoreApi
import app.phantom.coreapi.HttpProbeRequest
import app.phantom.coreapi.SpeedResult
import app.phantom.coreapi.Verdict
import app.phantom.coreapi.auto.AutoModeConfig
import java.util.regex.Pattern
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit

sealed interface SelectOutcome {
    data class Picked(val winner: Ranked, val reserve: List<Ranked>, val rejected: Map<Long, RejectReason>, val newExits: Map<Long, CachedExit>) : SelectOutcome
    data class NoneQualified(val rejected: Map<Long, RejectReason>) : SelectOutcome
    data class CheckBroken(val checkName: String, val rejected: Map<Long, RejectReason>) : SelectOutcome
}

/**
 * Auto-mode selection, spec 6.2, stages in order of cost: name → ping → exit country → required
 * checks → speed → sort. Every dropped candidate gets a [RejectReason]. [clock] is in milliseconds.
 * `unknown` from a check is never a pass; an exit that cannot be determined is never a pass.
 */
class Selector(
    private val core: CoreApi,
    private val checks: CheckRunner,
    private val clock: () -> Long,
    private val testUrl: String,
    private val speedUrl: String = DEFAULT_SPEED_URL,
) {
    private data class Alive(val c: Candidate, val latencyMs: Int, val exit: CachedExit?)

    suspend fun select(mode: AutoModeConfig, candidates: List<Candidate>, required: List<NamedCheck>): SelectOutcome {
        val rejected = linkedMapOf<Long, RejectReason>()
        val newExits = linkedMapOf<Long, CachedExit>()

        // 1. Name.
        val names = NameFilter(mode)
        val named = candidates.filter { c -> names.reject(c.name)?.also { rejected[c.serverId] = it } == null }

        // 2. Ping, in parallel; survivors in ping order (ties keep input order).
        var alive = boundedMap(named) { c -> c to core.urlTest(c.probe, testUrl, PING_TIMEOUT_MS) }
            .mapNotNull { (c, result) ->
                val reason = latencyReject(mode, result)
                if (reason != null) { rejected[c.serverId] = reason; null } else Alive(c, result.getOrThrow(), c.cachedExit)
            }
            .sortedBy { it.latencyMs }

        // 3. Exit country.
        if (mode.excludeExitCountries.isNotEmpty()) {
            alive = boundedMap(alive) { a -> a to resolveExit(a.c) }.mapNotNull { (a, resolved) ->
                val (exit, fresh) = resolved
                if (fresh && exit != null) newExits[a.c.serverId] = exit
                val reason = exitReject(mode, exit)
                if (reason != null) { rejected[a.c.serverId] = reason; null } else a.copy(exit = exit)
            }
        }

        // 4. Required checks over the survivors, in ping order; a broken check aborts selection.
        for (check in required) {
            if (alive.isEmpty()) break
            val outcomes = boundedMap(alive) { a ->
                a to checks.run(check.spec, check.sapisid, check.origin, CheckTarget(a.c.key, a.c.probe))
            }
            if (BrokenCheckDetector.isBroken(outcomes.map { it.second })) {
                return SelectOutcome.CheckBroken(check.spec.name, rejected)
            }
            alive = outcomes.mapNotNull { (a, outcome) ->
                if (outcome.verdict == Verdict.OK) a
                else { rejected[a.c.serverId] = RejectReason.Check(check.spec.name, outcome.verdict); null }
            }
        }

        // 5. Speed, one at a time, in batches of speedTopN until a batch yields a pass.
        val measured = mutableListOf<Ranked>()
        val unmeasured: List<Alive>
        if (speedFilterOn(mode)) {
            val batch = mode.speedTopN.coerceAtLeast(1)
            var next = 0
            while (next < alive.size && measured.isEmpty()) {
                for (a in alive.subList(next, minOf(next + batch, alive.size))) {
                    val result = core.speedTest(a.c.probe, speedUrlFor(mode), SPEED_TIMEOUT_MS)
                    val reason = speedReject(mode, result)
                    if (reason != null) rejected[a.c.serverId] = reason
                    else measured += Ranked(a.c, a.latencyMs, result.getOrThrow(), a.exit)
                }
                next += batch
            }
            unmeasured = alive.drop(next)
        } else {
            unmeasured = alive
        }

        // 6. Sort: measured by the mode's criterion, then the never-measured by ping.
        val sortedMeasured = if (mode.sortBy == SORT_SPEED) {
            measured.sortedWith(compareByDescending<Ranked> { it.speed?.dlBps ?: 0 }.thenBy { it.latencyMs })
        } else {
            measured.sortedBy { it.latencyMs }
        }
        val ranked = sortedMeasured + unmeasured.map { Ranked(it.c, it.latencyMs, null, it.exit) }
        if (ranked.isEmpty()) return SelectOutcome.NoneQualified(rejected)
        return SelectOutcome.Picked(ranked.first(), ranked.drop(1), rejected, newExits)
    }

    /** Ping + required checks; for picking from the reserve. null = passed. */
    suspend fun quickCheck(mode: AutoModeConfig, c: Candidate, required: List<NamedCheck>): RejectReason? {
        latencyReject(mode, core.urlTest(c.probe, testUrl, PING_TIMEOUT_MS))?.let { return it }
        return checksReject(c, required)
    }

    /** Ping + exit country (only when the cache is older than 24 h) + required checks + speed. null = passed. */
    suspend fun fullRecheck(mode: AutoModeConfig, c: Candidate, required: List<NamedCheck>): RejectReason? = recheck(mode, c, required).reason

    /** [fullRecheck] with what it measured, so the caller can store it (a fresh exit above all: else every recheck re-probes). */
    suspend fun recheck(mode: AutoModeConfig, c: Candidate, required: List<NamedCheck>): Recheck {
        val ping = core.urlTest(c.probe, testUrl, PING_TIMEOUT_MS)
        latencyReject(mode, ping)?.let { return Recheck(it, ping.getOrNull(), null, null, emptyMap()) }
        var freshExit: CachedExit? = null
        if (mode.excludeExitCountries.isNotEmpty()) {
            val (exit, fresh) = resolveExit(c)
            if (fresh) freshExit = exit
            exitReject(mode, exit)?.let { return Recheck(it, ping.getOrNull(), freshExit, null, emptyMap()) }
        }
        val verdicts = linkedMapOf<Long, Verdict>()
        checksReject(c, required, verdicts)?.let { return Recheck(it, ping.getOrNull(), freshExit, null, verdicts) }
        var speed: SpeedResult? = null
        if (speedFilterOn(mode)) {
            val result = core.speedTest(c.probe, speedUrlFor(mode), SPEED_TIMEOUT_MS)
            speed = result.getOrNull()
            speedReject(mode, result)?.let { return Recheck(it, ping.getOrNull(), freshExit, speed, verdicts) }
        }
        return Recheck(null, ping.getOrNull(), freshExit, speed, verdicts)
    }

    private suspend fun checksReject(c: Candidate, required: List<NamedCheck>, verdicts: MutableMap<Long, Verdict>? = null): RejectReason? {
        for (check in required) {
            val outcome = checks.run(check.spec, check.sapisid, check.origin, CheckTarget(c.key, c.probe))
            verdicts?.put(check.id, outcome.verdict)
            if (outcome.verdict != Verdict.OK) return RejectReason.Check(check.spec.name, outcome.verdict)
        }
        return null
    }

    /**
     * A download URL when only download speed is filtered; with an upload threshold the core's full
     * test (empty URL: speedtest.net download and upload) — a download URL measures no upload, so every
     * server would fail it.
     */
    private fun speedUrlFor(mode: AutoModeConfig): String =
        if (mode.minUlMbps > 0) "" else speedUrl.ifBlank { DEFAULT_SPEED_URL }

    /** The cached exit when younger than 24 h, otherwise a fresh trace probe; second = probed now. */
    private suspend fun resolveExit(c: Candidate): Pair<CachedExit?, Boolean> {
        val cached = c.cachedExit
        if (cached != null && clock() - cached.at < EXIT_CACHE_MS) return cached to false
        val body = core.httpProbe(c.probe, HttpProbeRequest(url = ExitCountry.TRACE_URL)).getOrNull()?.body
        return body?.let { ExitCountry.parse(it, clock()) } to true
    }

    private fun latencyReject(mode: AutoModeConfig, result: Result<Int>): RejectReason? {
        val ms = result.getOrNull() ?: return RejectReason.Unreachable
        return if (mode.maxLatencyMs > 0 && ms > mode.maxLatencyMs) RejectReason.Latency(ms, mode.maxLatencyMs) else null
    }

    private fun exitReject(mode: AutoModeConfig, exit: CachedExit?): RejectReason? = when {
        exit == null -> RejectReason.ExitUnknown
        mode.excludeExitCountries.any { it.equals(exit.country, ignoreCase = true) } -> RejectReason.ExitCountry(exit.country)
        else -> null
    }

    /** A failed speed test counts as unreachable; a measured value below a threshold (0 included) fails. */
    private fun speedReject(mode: AutoModeConfig, result: Result<SpeedResult>): RejectReason? {
        val speed = result.getOrNull() ?: return RejectReason.Unreachable
        val dlFails = mode.minDlMbps > 0 && speed.dlBps < bytesPerSecond(mode.minDlMbps)
        val ulFails = mode.minUlMbps > 0 && speed.ulBps < bytesPerSecond(mode.minUlMbps)
        if (!dlFails && !ulFails) return null
        return RejectReason.Speed(mbps(speed.dlBps), mode.minDlMbps, mbps(speed.ulBps), mode.minUlMbps)
    }

    private fun speedFilterOn(mode: AutoModeConfig) = mode.minDlMbps > 0 || mode.minUlMbps > 0

    private suspend fun <T, R> boundedMap(items: List<T>, block: suspend (T) -> R): List<R> = coroutineScope {
        val gate = Semaphore(MAX_PARALLEL)
        items.map { async { gate.withPermit { block(it) } } }.awaitAll()
    }

    /** Name patterns; an invalid pattern rejects everything (visibly) rather than filtering nothing. */
    private class NameFilter(private val mode: AutoModeConfig) {
        private val include = compile(mode.nameInclude)
        private val exclude = compile(mode.nameExclude)

        fun reject(name: String): RejectReason? {
            if (mode.nameInclude.isNotEmpty() && include?.containsMatchIn(name) != true) return RejectReason.Name(mode.nameInclude)
            if (mode.nameExclude.isNotEmpty() && (exclude == null || exclude.containsMatchIn(name))) return RejectReason.Name(mode.nameExclude)
            return null
        }

        // UNICODE_CASE makes an inline (?i) fold Cyrillic too ("(?i)авто" must match "Авто").
        private fun compile(p: String): Regex? =
            if (p.isEmpty()) null else runCatching { Pattern.compile(p, Pattern.UNICODE_CASE).toRegex() }.getOrNull()
    }

    companion object {
        /** Download-only speed test: 25 MB from Cloudflare. */
        const val DEFAULT_SPEED_URL = "https://speed.cloudflare.com/__down?bytes=25000000"

        private const val MAX_PARALLEL = 16
        private const val PING_TIMEOUT_MS = 5000
        private const val SPEED_TIMEOUT_MS = 20_000
        private const val EXIT_CACHE_MS = 24 * 3_600_000L
        private const val SORT_SPEED = "speed"

        private fun bytesPerSecond(mbps: Double): Double = mbps * 1_000_000 / 8
        private fun mbps(bytesPerSecond: Long): Double = bytesPerSecond * 8 / 1_000_000.0
    }
}
