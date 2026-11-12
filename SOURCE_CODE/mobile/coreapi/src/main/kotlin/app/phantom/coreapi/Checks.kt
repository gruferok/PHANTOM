package app.phantom.coreapi

import kotlinx.serialization.Serializable

/** Wire verdicts for a service check; `unknown` is never treated as a pass (see spec 5.1/6.2). */
enum class Verdict(val wire: String) {
    OK("ok"),
    REGION_BLOCKED("region_blocked"),
    UNREACHABLE("unreachable"),
    UNKNOWN("unknown");

    companion object {
        fun of(s: String) = entries.firstOrNull { it.wire == s } ?: UNKNOWN
    }
}

@Serializable
data class CheckRuleSpec(val match: String, val value: String, val header: String = "", val verdict: String)

@Serializable
data class CheckSpec(
    val name: String,
    val url: String,
    val method: String = "GET",
    val headers: List<List<String>> = emptyList(),
    val body: String = "",
    val rules: List<CheckRuleSpec> = emptyList(),
    val defaultVerdict: String = "unknown",
    val timeoutMs: Int = 8000,
)

data class CheckOutcome(val verdict: Verdict, val matchedRule: String, val status: Int, val error: String?)
