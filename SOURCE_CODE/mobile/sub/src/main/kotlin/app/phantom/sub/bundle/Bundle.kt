package app.phantom.sub.bundle

import app.phantom.config.route.RuleSpec
import app.phantom.coreapi.CheckRuleSpec
import kotlinx.serialization.SerialName
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.JsonObject

/**
 * How one identity field resolves, as written on the wire by a bundle (spec 9.1,
 * `docs/mobile/bundle-v1.md` 3.2): the desktop writes `inherit`/`omit`/`custom`, lowercase.
 * Deliberately a separate type from [app.phantom.data.entity.FieldMode] (which serializes as
 * `INHERIT`/`OMIT`/`CUSTOM`, its Kotlin enum names) rather than adding `@SerialName` there —
 * per controller ruling, the bundle's wire format doesn't drive `:data`'s entity. The importer
 * maps one onto the other explicitly ([BundleImporter]).
 */
@Serializable
enum class BundleFieldMode {
    @SerialName("inherit") INHERIT,
    @SerialName("omit") OMIT,
    @SerialName("custom") CUSTOM,
}

/** `Field` in `docs/mobile/bundle-v1.md` 3.2. */
@Serializable
data class BundleIdentityField(val mode: BundleFieldMode, val value: String = "")

/** `Identity` in `docs/mobile/bundle-v1.md` 3.2. */
@Serializable
data class BundleIdentity(
    val key: String,
    val name: String,
    val userAgent: BundleIdentityField,
    val hwid: BundleIdentityField,
    val os: BundleIdentityField,
    val osVersion: BundleIdentityField,
    val model: BundleIdentityField,
    val extraHeaders: List<List<String>> = emptyList(),
    val urlParams: List<List<String>> = emptyList(),
)

/** `Subscription` in `docs/mobile/bundle-v1.md` 3.3. `url` is a secret: never logged. */
@Serializable
data class BundleSubscription(
    val name: String,
    val url: String,
    val identity: String? = null,
    val autoUpdateHours: Int = 12,
)

/** `Server` in `docs/mobile/bundle-v1.md` 3.4: a server "from rules", referenced by a route rule as `server:<key>`. */
@Serializable
data class BundleServer(val key: String, val name: String, val link: String)

/** `RouteProfile` in `docs/mobile/bundle-v1.md` 3.5. `rules` is the mobile `:config` [RuleSpec] directly. */
@Serializable
data class BundleRouteProfile(
    val name: String,
    val final: String = "proxy",
    val rules: List<RuleSpec>,
    val skipped: List<String> = emptyList(),
    val active: Boolean = false,
)

/** `Check` in `docs/mobile/bundle-v1.md` 3.6. `headers`/`authSapisid` are secrets: never logged. */
@Serializable
data class BundleCheck(
    val name: String,
    val url: String,
    val method: String = "GET",
    val headers: List<List<String>> = emptyList(),
    val body: String = "",
    val rules: List<CheckRuleSpec> = emptyList(),
    val defaultVerdict: String = "unknown",
    val timeoutMs: Int = 8000,
    val authSapisid: String = "",
    val authOrigin: String = "",
)

/** The PHANTOM-for-phone package (spec 9.1, `docs/mobile/bundle-v1.md`). */
@Serializable
data class Bundle(
    val version: Int,
    val exportedAt: String,
    val identities: List<BundleIdentity> = emptyList(),
    val subscriptions: List<BundleSubscription> = emptyList(),
    val servers: List<BundleServer> = emptyList(),
    val routeProfiles: List<BundleRouteProfile> = emptyList(),
    val serviceChecks: List<BundleCheck> = emptyList(),
    val autoModes: List<JsonObject> = emptyList(),
)
