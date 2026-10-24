package app.phantom.sub.route

import app.phantom.config.route.RuleSpec
import app.phantom.sub.bundle.BundleRouteProfile
import app.phantom.sub.bundle.decodeBase64Text
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive

private const val DEEP_LINK_PREFIX = "phantom://route/"
private const val KIND = "throne-route-profile"

/** Fixed outbound tokens the desktop can write (`include/database/entities/RouteRule.h`
 * `outboundIDToString`) that also exist on the phone (spec 7.2 only defines `proxy`/`direct`/
 * `block`/`server:<id>` outbounds — no `warp-bypass` or `zapret`). */
private val FIXED_OUTBOUNDS_ON_PHONE = setOf("proxy", "direct", "block")

/** `route_rules` fields the phone has nothing to match against (no process list, no inbound
 * tags) — a rule using one would, without it, match everything (`docs/mobile/bundle-v1.md` 3.5). */
private val UNSUPPORTED_MATCH_FIELDS = listOf("process_name", "process_path", "process_path_regex", "inbound")

/**
 * Reads a desktop routing-profile share: `phantom://route/<base64>`, or the same JSON bare or
 * base64 (`RouteProfile::ToShareLink`/`FromShareInput`, `src/database/entities/RouteProfile.cpp`
 * around lines 386-400; rule shape from `RouteRule::to_share_json`,
 * `src/database/entities/RouteRule.cpp`). Used by `LinkImporter` for a `phantom://route/` link
 * and by [RemoteRouteUpdater] for a remote profile's fetched body.
 *
 * This is a different, older, PC-to-PC sharing format from a bundle's own `RouteProfile` entries
 * (spec 9.1): its rules are the desktop's `route_rules` shape verbatim, including fields the
 * phone can't express (`process_*`, `inbound`, `override_address`/`override_port`) and an
 * `outbound` written as a profile *display name* rather than a bundle `server:<key>` — the phone
 * has no local profile to resolve that name against, so those rules are dropped into the returned
 * [BundleRouteProfile.skipped] rather than imported wrong. [BundleRouteProfile.active] is always
 * `false` here; this format carries no such flag.
 */
internal object DesktopRouteFormat {
    private val json = Json { ignoreUnknownKeys = true }

    fun parse(text: String): Result<BundleRouteProfile> {
        val trimmed = text.trim()
        if (trimmed.isEmpty()) return Result.failure(IllegalArgumentException("empty input"))
        val body = if (trimmed.startsWith(DEEP_LINK_PREFIX, ignoreCase = true)) {
            trimmed.substring(DEEP_LINK_PREFIX.length)
        } else {
            trimmed
        }
        if (body.isEmpty()) return Result.failure(IllegalArgumentException("deep link has no data"))

        return try {
            val jsonText = resolveToJson(body)
                ?: return Result.failure(IllegalArgumentException("input is not valid JSON, base64, or a route link"))
            val root = json.parseToJsonElement(jsonText).jsonObject
            if (root["kind"]?.jsonPrimitive?.contentOrNull != KIND) {
                return Result.failure(IllegalArgumentException("unrecognized route object"))
            }
            if (root["raw"]?.jsonPrimitive?.booleanOrNull == true) {
                return Result.failure(IllegalArgumentException("raw routing profiles are not supported on the phone"))
            }
            Result.success(parseProfile(root))
        } catch (e: Exception) {
            Result.failure(e)
        }
    }

    /** Raw JSON first, then base64 (url-safe or standard) — same fallback order as `FromShareInput`. */
    private fun resolveToJson(body: String): String? {
        if (looksLikeJson(body)) return body
        return decodeBase64Text(body)?.takeIf { looksLikeJson(it) }
    }

    private fun looksLikeJson(s: String): Boolean = s.trim().let { it.startsWith("{") || it.startsWith("[") }

    private fun parseProfile(root: JsonObject): BundleRouteProfile {
        val name = root["name"]?.jsonPrimitive?.contentOrNull ?: ""
        val rulesArray = root["rules"]?.jsonArray

        val skipped = mutableListOf<String>()
        val defaultOutbound = root["default_outbound"]?.jsonPrimitive?.contentOrNull ?: "proxy"
        val final = resolveFinal(defaultOutbound, skipped)

        val rules = mutableListOf<RuleSpec>()
        var fallbackNum = 1
        rulesArray?.forEach { element ->
            val obj = element as? JsonObject ?: return@forEach
            val ruleName = obj["name"]?.jsonPrimitive?.contentOrNull?.ifEmpty { null } ?: "rule_${fallbackNum++}"
            val skipReason = skipReasonFor(obj)
            if (skipReason != null) {
                skipped += "$ruleName: $skipReason"
            } else {
                rules += toRuleSpec(obj, ruleName)
            }
        }
        return BundleRouteProfile(name = name, final = final, rules = rules, skipped = skipped, active = false)
    }

    /**
     * Maps a profile's `default_outbound` (`outboundIDToString`,
     * `include/database/entities/RouteRule.h`) onto the phone's `final` (`proxy`|`direct`, spec
     * 7.2): `direct` and `zapret` both mean "goes out directly" on the desktop
     * (`isDirectLikeOutbound`), so both become `direct`, no note needed; `proxy` is `proxy`;
     * anything else (`block`, `warp-bypass`, an unrecognised token) has no equivalent fallback
     * behaviour on the phone, so it becomes `proxy` with a line in [skipped] — same wording style
     * as the desktop exporter's own skip reasons (`docs/mobile/bundle-v1.md` 3.5).
     */
    private fun resolveFinal(tag: String, skipped: MutableList<String>): String = when (tag) {
        "direct", "zapret" -> "direct"
        "proxy" -> "proxy"
        else -> {
            skipped += "final $tag: not available on the phone, proxy is used instead"
            "proxy"
        }
    }

    /** True for the actions whose `outbound` decides where a connection goes — `route` and
     * `bypass` are the same thing on the wire (`RouteRule.cpp:140,145`: both carry
     * `override_address`/`override_port`/`outbound`); the phone's [RuleSpec.action] doesn't have
     * a separate `bypass` value, so [toRuleSpec] folds it into `route`. */
    private fun actionPicksOutbound(action: String): Boolean = action == "route" || action == "bypass"

    /** Null when the rule can be represented on the phone; otherwise the reason it was skipped,
     * matching the vocabulary `docs/mobile/bundle-v1.md` 3.5 documents for the bundle exporter. */
    private fun skipReasonFor(obj: JsonObject): String? {
        for (field in UNSUPPORTED_MATCH_FIELDS) {
            val values = obj[field]?.jsonArray?.mapNotNull { it.jsonPrimitive.contentOrNull } ?: emptyList()
            if (values.isNotEmpty()) return "$field ${values.joinToString(", ")}"
        }
        if (obj.containsKey("override_address") || obj.containsKey("override_port")) {
            return "override_address/override_port: not supported on the phone"
        }
        val action = obj["action"]?.jsonPrimitive?.contentOrNull ?: "route"
        if (actionPicksOutbound(action)) {
            val outbound = obj["outbound"]?.jsonPrimitive?.contentOrNull ?: "proxy"
            if (outbound !in FIXED_OUTBOUNDS_ON_PHONE) {
                return if (outbound == "warp-bypass" || outbound == "zapret") {
                    "outbound $outbound: not available on the phone"
                } else {
                    "outbound \"$outbound\": profile not available on the phone"
                }
            }
        }
        return null
    }

    private fun toRuleSpec(obj: JsonObject, name: String): RuleSpec {
        val rawAction = obj["action"]?.jsonPrimitive?.contentOrNull ?: "route"
        val outbound = if (actionPicksOutbound(rawAction)) obj["outbound"]?.jsonPrimitive?.contentOrNull ?: "proxy" else "proxy"
        // RuleSpec has no separate "bypass" action; on the wire it means exactly what "route" means.
        val action = if (rawAction == "bypass") "route" else rawAction

        return RuleSpec(
            name = name,
            ipVersion = obj["ip_version"]?.jsonPrimitive?.intOrNull,
            network = obj["network"]?.jsonPrimitive?.contentOrNull?.let { listOf(it) } ?: emptyList(),
            protocol = obj["protocol"]?.jsonPrimitive?.contentOrNull?.let { listOf(it) } ?: emptyList(),
            domain = stringList(obj, "domain"),
            domainSuffix = stringList(obj, "domain_suffix"),
            domainKeyword = stringList(obj, "domain_keyword"),
            domainRegex = stringList(obj, "domain_regex"),
            sourceIpCidr = stringList(obj, "source_ip_cidr"),
            sourceIpIsPrivate = obj["source_ip_is_private"]?.jsonPrimitive?.booleanOrNull ?: false,
            ipCidr = stringList(obj, "ip_cidr"),
            ipIsPrivate = obj["ip_is_private"]?.jsonPrimitive?.booleanOrNull ?: false,
            sourcePort = intList(obj, "source_port"),
            sourcePortRange = stringList(obj, "source_port_range"),
            port = intList(obj, "port"),
            portRange = stringList(obj, "port_range"),
            ruleSet = stringList(obj, "rule_set"),
            wifiSsid = stringList(obj, "wifi_ssid"),
            wifiBssid = stringList(obj, "wifi_bssid"),
            invert = obj["invert"]?.jsonPrimitive?.booleanOrNull ?: false,
            action = action,
            outbound = outbound,
            rejectMethod = obj["reject_method"]?.jsonPrimitive?.contentOrNull,
            strategy = obj["strategy"]?.jsonPrimitive?.contentOrNull,
        )
    }

    private fun stringList(obj: JsonObject, key: String): List<String> =
        obj[key]?.jsonArray?.mapNotNull { it.jsonPrimitive.contentOrNull } ?: emptyList()

    private fun intList(obj: JsonObject, key: String): List<Int> =
        obj[key]?.jsonArray?.mapNotNull { it.jsonPrimitive.intOrNull } ?: emptyList()
}
