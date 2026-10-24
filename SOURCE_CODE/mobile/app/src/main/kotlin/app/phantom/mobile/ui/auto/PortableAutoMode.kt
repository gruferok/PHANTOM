package app.phantom.mobile.ui.auto

import app.phantom.coreapi.auto.AutoModeConfig
import app.phantom.data.repo.CheckRepo
import app.phantom.data.repo.SubscriptionRepo
import kotlinx.coroutines.flow.first
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json

/** Spec 6.1's portable auto mode format, shared with the future desktop v2: subscriptions by
 * URL and required checks by name, not by this install's local ids — a mode exported from one
 * phone (or PC) means the same thing imported into another. `sources.servers` is already
 * portable as stored (`AutoModeConfig.sourceServerKeys` is identityKeys, spec 5.3). */
@Serializable
data class PortableAutoMode(
    val version: Int = 1,
    val name: String,
    val sources: PortableSources = PortableSources(),
    val nameInclude: String = "",
    val nameExclude: String = "",
    val maxLatencyMs: Int = 800,
    val minDlMbps: Double = 0.0,
    val minUlMbps: Double = 0.0,
    val requiredChecks: List<String> = emptyList(),
    val excludeExitCountries: List<String> = emptyList(),
    val sortBy: String = "latency",
    val speedTopN: Int = 3,
    val recheckMinutes: Int = 10,
    val reselectMinutes: Int = 120,
    val failuresToSwitch: Int = 2,
)

@Serializable
data class PortableSources(val subscriptions: List<String> = emptyList(), val servers: List<String> = emptyList())

private val portableJson = Json { prettyPrint = true; ignoreUnknownKeys = true }

fun PortableAutoMode.encode(): String = portableJson.encodeToString(PortableAutoMode.serializer(), this)

/** The `Result` this actually decodes through — kept separate from [decodePortableAutoMode] so a
 * failed import can show *why* (review finding: silently doing nothing on a bad paste is its own
 * trap, smaller cousin of the ImportScreen one), without every other caller that only cares
 * "did this work" needing to unwrap a `Result` for no reason. */
fun decodePortableAutoModeResult(text: String): Result<PortableAutoMode> =
    runCatching { portableJson.decodeFromString(PortableAutoMode.serializer(), text.trim()) }

fun decodePortableAutoMode(text: String): PortableAutoMode? = decodePortableAutoModeResult(text).getOrNull()

/** Local ids -> URL/name (spec 6.1), for "Поделиться". A subscription/check this install has
 * since deleted is silently dropped from the export — nothing else to resolve it to. */
suspend fun AutoModeConfig.toPortable(subscriptions: SubscriptionRepo, checks: CheckRepo): PortableAutoMode {
    val subsById = subscriptions.observeAll().first().associateBy { it.id }
    val checksById = checks.observeChecks().first().associateBy { it.id }
    return PortableAutoMode(
        name = name,
        sources = PortableSources(
            subscriptions = sourceSubscriptionIds.mapNotNull { subsById[it]?.url },
            servers = sourceServerKeys,
        ),
        nameInclude = nameInclude,
        nameExclude = nameExclude,
        maxLatencyMs = maxLatencyMs,
        minDlMbps = minDlMbps,
        minUlMbps = minUlMbps,
        requiredChecks = requiredCheckIds.mapNotNull { checksById[it]?.name },
        excludeExitCountries = excludeExitCountries,
        sortBy = sortBy,
        speedTopN = speedTopN,
        recheckMinutes = recheckMinutes,
        reselectMinutes = reselectMinutes,
        failuresToSwitch = failuresToSwitch,
    )
}

/** URL/name -> local ids, for import. A URL/name this install doesn't have yet is dropped —
 * the mode still imports with the sources it *could* resolve, per the same "don't fail the whole
 * import over one unresolved reference" spirit as `BundleImporter`'s warnings. */
suspend fun PortableAutoMode.toConfig(subscriptions: SubscriptionRepo, checks: CheckRepo): AutoModeConfig {
    val subsByUrl = subscriptions.observeAll().first().associateBy { it.url }
    val checksByName = checks.observeChecks().first().associateBy { it.name }
    return AutoModeConfig(
        name = name,
        sourceSubscriptionIds = sources.subscriptions.mapNotNull { subsByUrl[it]?.id },
        sourceServerKeys = sources.servers,
        nameInclude = nameInclude,
        nameExclude = nameExclude,
        maxLatencyMs = maxLatencyMs,
        minDlMbps = minDlMbps,
        minUlMbps = minUlMbps,
        requiredCheckIds = requiredChecks.mapNotNull { checksByName[it]?.id },
        excludeExitCountries = excludeExitCountries,
        sortBy = sortBy,
        speedTopN = speedTopN,
        recheckMinutes = recheckMinutes,
        reselectMinutes = reselectMinutes,
        failuresToSwitch = failuresToSwitch,
    )
}
