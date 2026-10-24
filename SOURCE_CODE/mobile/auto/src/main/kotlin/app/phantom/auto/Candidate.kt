package app.phantom.auto

import app.phantom.coreapi.CheckSpec
import app.phantom.coreapi.ProbeOutbound
import app.phantom.coreapi.SpeedResult
import app.phantom.coreapi.Verdict

/** A server offered to an auto mode, with the exit it was last seen on (if any). */
data class Candidate(val serverId: Long, val key: String, val name: String, val probe: ProbeOutbound, val cachedExit: CachedExit?)

/** Exit country and address from cdn-cgi/trace; [at] is the clock time (ms) of the probe. */
data class CachedExit(val country: String, val ip: String, val at: Long)

/** A candidate that passed selection. [speed] is null when it was never measured ("скорость не проверена"). */
data class Ranked(val candidate: Candidate, val latencyMs: Int, val speed: SpeedResult?, val exit: CachedExit?)

/** A required service check resolved by the caller, with the session it signs with. */
data class NamedCheck(val id: Long, val spec: CheckSpec, val sapisid: String, val origin: String)

/**
 * One recheck of a server: [reason] null = passed. The rest is what was measured on the way —
 * [latencyMs] null when unreachable, [freshExit] only when the trace was probed now (not the cache),
 * [checks] by check id for the checks that ran.
 */
data class Recheck(
    val reason: RejectReason?,
    val latencyMs: Int?,
    val freshExit: CachedExit?,
    val speed: SpeedResult?,
    val checks: Map<Long, Verdict>,
)
