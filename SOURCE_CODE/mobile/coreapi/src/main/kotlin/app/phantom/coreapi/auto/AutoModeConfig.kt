package app.phantom.coreapi.auto

import kotlinx.serialization.Serializable

/**
 * In-app form of an auto mode (spec 6.1). Sources and required checks are referenced by id here;
 * the portable export form used for PC interop (subscriptions by URL, checks by name) is a
 * separate type added in task 19.
 */
@Serializable
data class AutoModeConfig(
    val version: Int = 1,
    val name: String,
    val sourceSubscriptionIds: List<Long> = emptyList(),
    val sourceServerKeys: List<String> = emptyList(),
    val nameInclude: String = "",
    val nameExclude: String = "",
    val maxLatencyMs: Int = 800,
    val minDlMbps: Double = 0.0,
    val minUlMbps: Double = 0.0,
    val requiredCheckIds: List<Long> = emptyList(),
    val excludeExitCountries: List<String> = emptyList(),
    val sortBy: String = "latency",
    val speedTopN: Int = 3,
    val recheckMinutes: Int = 10,
    val reselectMinutes: Int = 120,
    val failuresToSwitch: Int = 2,
)
