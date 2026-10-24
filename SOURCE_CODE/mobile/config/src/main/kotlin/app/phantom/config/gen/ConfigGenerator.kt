package app.phantom.config.gen

import app.phantom.config.IdentityKey
import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.config.route.AppsMode
import app.phantom.config.route.RouteSpec
import app.phantom.coreapi.ProbeOutbound
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.add
import kotlinx.serialization.json.put

data class CoreSettings(val mtu: Int = 1500, val remoteDns: String = "https://8.8.8.8/dns-query", val ipv6: Boolean = false, val logLevel: String = "info")

data class GenerateInput(
    val server: ServerSpec,
    val route: RouteSpec,
    val settings: CoreSettings,
    val ruleSetFiles: Map<String, String>, // rule-set name -> absolute .srs path, existing files only
    val ruleServers: Map<Long, ServerSpec>, // for rules with outbound = "server:<id>"
    val ownPackage: String,
    val generation: Int = 1,
    val bridgePort: Int = 10808 + generation, // Xray socks inbound; CoreController picks a free port
    val bridgeSecret: String = "phantom", // socks login/password; CoreController passes random 16 hex
)

data class GeneratedConfig(val singbox: String, val xray: String?, val warnings: List<String>, val bridgePortsUsed: Int)

/**
 * Thrown when a server's protocol isn't buildable by this generator. Currently only WireGuard:
 * sing-box 1.13+ removed the WireGuard *outbound* in favour of a top-level `endpoints[]`
 * construct, which doesn't fit this generator's per-server-outbound model — controller ruling:
 * WireGuard is not supported in v1.
 */
class UnsupportedServerException(message: String) : Exception(message)

/** Builds a sing-box (+ optional Xray bridge) config from a [ServerSpec] and [RouteSpec] (spec 7.2; PC counterpart: `src/configs/generate.cpp`). */
object ConfigGenerator {
    private const val PROBE_PORT = 19810
    private const val WIREGUARD_UNSUPPORTED_MESSAGE = "WireGuard не поддерживается в этой версии"
    const val CHAIN_UNSUPPORTED_MESSAGE =
        "Цепочка через эталон поддерживается только для серверов sing-box: у сервера на Xray нет отдельного outbound, через который можно проложить путь"

    fun generate(input: GenerateInput): GeneratedConfig {
        if (input.server.protocol == "wireguard") throw UnsupportedServerException(WIREGUARD_UNSUPPORTED_MESSAGE)

        val warnings = mutableListOf<String>()
        val mainTag = "server@${input.generation}"

        val rulesResult = Rules.build(input.route, input.ruleSetFiles, input.ruleServers, warnings)

        val bridgeTargets = mutableListOf<Pair<String, ServerSpec>>()
        if (input.server.core == CoreKind.XRAY) bridgeTargets += mainTag to input.server
        for (id in rulesResult.usedServerIds) {
            val spec = input.ruleServers[id] ?: continue
            if (spec.core == CoreKind.XRAY) bridgeTargets += "rule-$id" to spec
        }
        val bridge = if (bridgeTargets.isNotEmpty()) XrayBridge.build(bridgeTargets, input.bridgePort, input.bridgeSecret) else null

        // Server addresses resolve through dns-direct on the outbound itself, not only through the
        // DNS rule for serverDomains: a server swapped in later (SwapOutbound) is not in that rule,
        // and dns-remote would go through the very proxy it is trying to reach.
        fun outboundFor(tag: String, spec: ServerSpec): JsonObject {
            val outbound = if (spec.core == CoreKind.XRAY) bridge!!.singboxOutbounds.getValue(tag) else Outbounds.build(spec, tag)
            return JsonObject(outbound + ("domain_resolver" to JsonPrimitive(Dns.DIRECT_TAG)))
        }

        val outbounds = buildJsonArray {
            add(outboundFor(mainTag, input.server))
            add(Outbounds.slot(mainTag))
            add(Outbounds.direct())
            add(Outbounds.block())
            for (id in rulesResult.usedServerIds) {
                val spec = input.ruleServers[id] ?: continue
                add(outboundFor("rule-$id", spec))
            }
        }

        val serverDomains = (listOf(input.server.address) + rulesResult.usedServerIds.mapNotNull { input.ruleServers[it]?.address }).distinct()

        val singbox = buildJsonObject {
            put("log", buildJsonObject { put("level", input.settings.logLevel) })
            put("dns", Dns.build(input.settings, serverDomains))
            put("inbounds", buildJsonArray { add(buildTun(input)) })
            put("outbounds", outbounds)
            put("route", buildJsonObject {
                put("rules", rulesResult.rules)
                put("rule_set", rulesResult.ruleSets)
                put("final", input.route.final)
                put("auto_detect_interface", true)
            })
            put("experimental", buildJsonObject {
                put("cache_file", buildJsonObject { put("enabled", true) })
            })
        }

        return GeneratedConfig(
            singbox = Json.encodeToString(JsonObject.serializer(), singbox),
            xray = bridge?.xrayConfig?.let { Json.encodeToString(JsonObject.serializer(), it) },
            warnings = warnings,
            bridgePortsUsed = bridgeTargets.size,
        )
    }

    /** The outbound used for a `CoreApi` probe/check call (spec 6.2/8): same shape `generate()` would use for this server, tagged "probe", with [ProbeOutbound.key] = the [IdentityKey] so [app.phantom.coreapi.FakeCoreApi] can key its canned responses on it. The outbound itself stays dialable: its `"server"` is the real address (the core needs it, and remaps the loopback bridge port by it). */
    fun probeFor(server: ServerSpec): ProbeOutbound {
        if (server.protocol == "wireguard") throw UnsupportedServerException(WIREGUARD_UNSUPPORTED_MESSAGE)

        val tag = "probe"
        val identity = IdentityKey.of(server)
        return if (server.core == CoreKind.XRAY) {
            val bridge = XrayBridge.build(listOf(tag to server), PROBE_PORT, "phantom")
            ProbeOutbound(
                outbound = bridge.singboxOutbounds.getValue(tag),
                xray = bridge.xrayConfig,
                key = identity,
            )
        } else {
            ProbeOutbound(outbound = Outbounds.build(server, tag), key = identity)
        }
    }

    /**
     * The outbound used to measure a server **through the group's reference server** — the way the
     * desktop's chained retry measures it. Both legs have to be sing-box outbounds this generator
     * built: an Xray leg is a local socks inbound, so dialing it through a detour would route
     * 127.0.0.1 through the reference instead of the server. A pair the core cannot chain is
     * refused here rather than measured wrong.
     */
    fun probeForChain(server: ServerSpec, reference: ServerSpec): ProbeOutbound {
        if (server.protocol == "wireguard" || reference.protocol == "wireguard") {
            throw UnsupportedServerException(WIREGUARD_UNSUPPORTED_MESSAGE)
        }
        if (server.core != CoreKind.SINGBOX || reference.core != CoreKind.SINGBOX) {
            throw UnsupportedServerException(CHAIN_UNSUPPORTED_MESSAGE)
        }
        val measured = probeFor(server)
        val hop = Outbounds.build(reference, "probe-reference")
        return measured.copy(detour = hop)
    }

    private fun buildTun(input: GenerateInput): JsonObject = buildJsonObject {
        put("type", "tun")
        put("tag", "tun-in")
        put("address", buildJsonArray {
            add("172.19.0.1/30")
            if (input.settings.ipv6) add("fdfe:dcba:9876::1/126")
        })
        put("mtu", input.settings.mtu)
        put("auto_route", true)
        put("stack", "mixed")

        // Android takes either an allow list or a deny list, never both, and the core maps
        // them onto VpnService.Builder the same way. Writing both used to leave the choice to
        // whichever side looked first — with an "only these apps" rule that is exactly the
        // capture path that must be predictable, so only one list is emitted.
        val onlyThese = input.route.appsMode == AppsMode.ONLY && input.route.apps.isNotEmpty()
        if (onlyThese) {
            // Our own package is not in the allow list, so it is outside the tunnel by
            // construction; adding it to exclude_package as well would be the second list.
            put("include_package", buildJsonArray { input.route.apps.forEach { add(it) } })
        } else {
            val exclude = mutableListOf(input.ownPackage)
            if (input.route.appsMode == AppsMode.EXCEPT) exclude += input.route.apps
            put("exclude_package", buildJsonArray { exclude.forEach { add(it) } })
        }
    }
}
