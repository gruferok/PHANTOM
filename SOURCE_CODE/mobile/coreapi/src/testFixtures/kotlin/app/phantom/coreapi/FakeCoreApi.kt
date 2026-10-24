package app.phantom.coreapi

import java.util.concurrent.atomic.AtomicInteger
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.contentOrNull

/**
 * In-memory [CoreApi] test double. Responses are keyed by [ProbeOutbound.key] (the IdentityKey
 * `ConfigGenerator.probeFor` sets), or by `probe.outbound["server"]` when the key is empty.
 */
class FakeCoreApi : CoreApi {
    /** null or a missing key = failure. */
    val latency = mutableMapOf<String, Int?>()

    /** (server, CheckSpec.name); a missing key = UNKNOWN. */
    val checks = mutableMapOf<Pair<String, String>, Verdict>()

    /** (server, CheckSpec.name) → error message; a present key makes serviceCheck fail (a core error, not a verdict). */
    val checkErrors = mutableMapOf<Pair<String, String>, String>()

    /** Body of cdn-cgi/trace; null (or missing) = failure. */
    val trace = mutableMapOf<String, String?>()

    /** null (or missing) = failure. */
    val speed = mutableMapOf<String, SpeedResult?>()

    val swaps = mutableListOf<ProbeOutbound>()

    var lastCheck: CheckSpec? = null
    var urlCalls = 0
    var traceCalls = 0
    var checkCalls = 0
    var speedCalls = 0

    /** Largest number of calls (across all methods) that were in flight at once. */
    var maxConcurrent = 0

    private val active = AtomicInteger(0)

    private inline fun <T> tracked(block: () -> T): T {
        val now = active.incrementAndGet()
        synchronized(this) { if (now > maxConcurrent) maxConcurrent = now }
        try {
            return block()
        } finally {
            active.decrementAndGet()
        }
    }

    private fun serverKey(probe: ProbeOutbound): String =
        probe.key.ifEmpty { (probe.outbound["server"] as? JsonPrimitive)?.contentOrNull ?: "" }

    override suspend fun urlTest(probe: ProbeOutbound, url: String, timeoutMs: Int): Result<Int> = tracked {
        urlCalls++
        val value = latency[serverKey(probe)]
        if (value != null) Result.success(value)
        else Result.failure(NoSuchElementException("no latency for server '${serverKey(probe)}'"))
    }

    override suspend fun httpProbe(probe: ProbeOutbound, request: HttpProbeRequest): Result<HttpProbeResponse> = tracked {
        traceCalls++
        val body = trace[serverKey(probe)]
        if (body != null) Result.success(HttpProbeResponse(status = 200, body = body))
        else Result.failure(NoSuchElementException("no trace for server '${serverKey(probe)}'"))
    }

    override suspend fun serviceCheck(probe: ProbeOutbound, check: CheckSpec): Result<CheckOutcome> = tracked {
        checkCalls++
        lastCheck = check
        checkErrors[serverKey(probe) to check.name]?.let { return@tracked Result.failure(IllegalStateException(it)) }
        val verdict = checks[serverKey(probe) to check.name] ?: Verdict.UNKNOWN
        Result.success(CheckOutcome(verdict = verdict, matchedRule = "", status = 0, error = null))
    }

    override suspend fun speedTest(probe: ProbeOutbound, url: String, timeoutMs: Int): Result<SpeedResult> = tracked {
        speedCalls++
        val value = speed[serverKey(probe)]
        if (value != null) Result.success(value)
        else Result.failure(NoSuchElementException("no speed for server '${serverKey(probe)}'"))
    }

    override suspend fun swapOutbound(probe: ProbeOutbound, interrupt: Boolean): Result<Unit> = tracked {
        swaps += probe
        Result.success(Unit)
    }
}
