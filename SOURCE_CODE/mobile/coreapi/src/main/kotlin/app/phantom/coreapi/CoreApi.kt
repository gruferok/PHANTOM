package app.phantom.coreapi

/**
 * Contract implemented by the gomobile-bound Go core (task 6) and by [FakeCoreApi] in tests.
 * Every call operates on a single already-built [ProbeOutbound]; the core never persists state
 * between calls beyond what a caller hands it again.
 */
interface CoreApi {
    suspend fun urlTest(probe: ProbeOutbound, url: String, timeoutMs: Int): Result<Int>
    suspend fun httpProbe(probe: ProbeOutbound, request: HttpProbeRequest): Result<HttpProbeResponse>
    suspend fun serviceCheck(probe: ProbeOutbound, check: CheckSpec): Result<CheckOutcome>
    suspend fun speedTest(probe: ProbeOutbound, url: String, timeoutMs: Int): Result<SpeedResult>
    suspend fun swapOutbound(probe: ProbeOutbound, interrupt: Boolean): Result<Unit>
}
