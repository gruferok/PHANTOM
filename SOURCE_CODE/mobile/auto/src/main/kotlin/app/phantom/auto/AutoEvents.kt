package app.phantom.auto

import app.phantom.coreapi.SpeedResult
import app.phantom.coreapi.Verdict
import app.phantom.coreapi.auto.AutoModeConfig

/** How the auto mode moves the VPN: a hot switch while it runs, a start when it begins. */
interface Switcher {
    suspend fun switchTo(serverId: Long, reason: String): Result<Unit>
    suspend fun startWith(serverId: Long): Result<Unit>

    /** False once a failed switch has taken the VPN down (a failed restart): the next move is then a start. */
    fun vpnUp(): Boolean = true
}

/** What the auto mode reports (spec 6.3): the service logs each one and turns some into notifications. */
sealed interface AutoEvent {
    data class Switched(val from: Long?, val to: Long, val reason: String) : AutoEvent
    data class CheckBroken(val checkName: String) : AutoEvent
    data class CheckRecovered(val checkName: String) : AutoEvent
    data class NoneQualified(val rejected: Map<Long, RejectReason>) : AutoEvent
    data class Reselected(val winner: Long, val switched: Boolean) : AutoEvent
}

/** The auto mode as its screen shows it. Times are clock milliseconds; null = no timer. */
data class AutoState(
    val running: Boolean = false,
    val current: Long? = null,
    val reserve: List<Long> = emptyList(),
    val rejected: Map<Long, RejectReason> = emptyMap(),
    val nextRecheckAt: Long? = null,
    val nextReselectAt: Long? = null,
)

/**
 * What one run of the auto mode works from, loaded afresh for every select and recheck.
 * [unusable]: servers of the sources the core cannot run (no [Candidate] could be built), with the
 * reason shown next to the other rejections.
 */
data class AutoInput(
    val mode: AutoModeConfig,
    val candidates: List<Candidate>,
    val checks: List<NamedCheck>,
    val unusable: Map<Long, RejectReason> = emptyMap(),
)

/** What a probe measured for one server, to be stored (ServerEntity, CheckResultEntity). Nulls: not measured. */
data class ProbeRecord(
    val serverId: Long,
    val at: Long,
    val latencyMs: Int? = null,
    val exit: CachedExit? = null,
    val speed: SpeedResult? = null,
    val checks: Map<Long, Verdict> = emptyMap(),
)
