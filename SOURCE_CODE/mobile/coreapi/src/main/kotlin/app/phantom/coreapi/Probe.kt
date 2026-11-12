package app.phantom.coreapi

import kotlinx.serialization.Serializable
import kotlinx.serialization.json.JsonObject

/**
 * A ready-to-run outbound (sing-box, plus an optional Xray leg) handed to the Go core for one
 * probe/check/swap call. [key] names the server it was built for (its IdentityKey) so test doubles
 * can tell probes apart; it never reaches the core.
 */
@Serializable
data class ProbeOutbound(
    val outbound: JsonObject,
    val xray: JsonObject? = null,
    val key: String = "",
    /** When set, [outbound] is dialed *through* this second sing-box outbound: the probe measures
     * an address the way the app will actually reach it, via the group's reference server. */
    val detour: JsonObject? = null,
)

@Serializable
data class HttpProbeRequest(
    val url: String,
    val method: String = "GET",
    val headers: List<List<String>> = emptyList(),
    val body: String = "",
    val timeoutMs: Int = 8000,
)

@Serializable
data class HttpProbeResponse(
    val status: Int,
    val headers: List<List<String>> = emptyList(),
    val body: String = "",
)

data class SpeedResult(val dlBps: Long, val ulBps: Long)
