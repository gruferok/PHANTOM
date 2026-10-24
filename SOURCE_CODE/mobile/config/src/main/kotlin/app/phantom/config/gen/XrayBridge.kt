package app.phantom.config.gen

import app.phantom.config.model.ServerSpec
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.add
import kotlinx.serialization.json.put

/**
 * One local Xray process bridges every Xray-only (`CoreKind.XRAY`) server in the config: each
 * gets its own `socks` inbound (a distinct port starting at `startPort`) and its own `vless`
 * outbound, wired together with a routing rule. sing-box then reaches each one through a plain
 * `socks` outbound on that port — the desktop's `outbound/socks[proxy]` bridge, generalised to
 * more than one hop so a rule-routed server can need Xray too, not just the main one.
 */
internal data class XrayBridgeResult(val xrayConfig: JsonObject, val singboxOutbounds: Map<String, JsonObject>)

internal object XrayBridge {
    fun build(targets: List<Pair<String, ServerSpec>>, startPort: Int, secret: String): XrayBridgeResult {
        val inbounds = mutableListOf<JsonObject>()
        val outbounds = mutableListOf<JsonObject>()
        val routingRules = mutableListOf<JsonObject>()
        val singboxOutbounds = LinkedHashMap<String, JsonObject>()

        targets.forEachIndexed { index, (tag, spec) ->
            val port = startPort + index
            val inboundTag = "bridge-in-$tag"
            val outboundTag = "bridge-out-$tag"

            inbounds += buildJsonObject {
                put("tag", inboundTag)
                put("listen", "127.0.0.1")
                put("port", port)
                put("protocol", "socks")
                put("settings", buildJsonObject {
                    put("auth", "password")
                    put("udp", true)
                    put("accounts", buildJsonArray {
                        add(buildJsonObject { put("user", secret); put("pass", secret) })
                    })
                })
            }
            outbounds += buildXrayOutbound(spec, outboundTag)
            routingRules += buildJsonObject {
                put("type", "field")
                put("inboundTag", buildJsonArray { add(inboundTag) })
                put("outboundTag", outboundTag)
            }
            singboxOutbounds[tag] = buildJsonObject {
                put("type", "socks"); put("tag", tag)
                put("server", "127.0.0.1"); put("server_port", port)
                put("version", "5")
                put("username", secret); put("password", secret)
            }
        }

        val xrayConfig = buildJsonObject {
            put("inbounds", buildJsonArray { inbounds.forEach { add(it) } })
            put("outbounds", buildJsonArray { outbounds.forEach { add(it) } })
            put("routing", buildJsonObject {
                put("domainStrategy", "AsIs")
                put("rules", buildJsonArray { routingRules.forEach { add(it) } })
            })
        }
        return XrayBridgeResult(xrayConfig, singboxOutbounds)
    }

    private fun buildXrayOutbound(spec: ServerSpec, tag: String): JsonObject = buildJsonObject {
        put("tag", tag)
        put("protocol", "vless")
        put("settings", buildJsonObject {
            put("vnext", buildJsonArray {
                add(buildJsonObject {
                    put("address", spec.address)
                    put("port", spec.port)
                    put("users", buildJsonArray {
                        add(buildJsonObject {
                            put("id", spec.uuid ?: "")
                            put("encryption", "none")
                            if (!spec.flow.isNullOrEmpty()) put("flow", spec.flow)
                        })
                    })
                })
            })
        })
        put("streamSettings", buildJsonObject {
            val network = spec.transport?.type?.ifEmpty { null } ?: "xhttp"
            put("network", network)
            val security = spec.tls?.security ?: "none"
            put("security", security)
            if (network == "xhttp") {
                put("xhttpSettings", buildJsonObject {
                    spec.transport?.host?.let { put("host", it) }
                    spec.transport?.path?.let { put("path", it) }
                    put("mode", spec.transport?.mode ?: "auto")
                    spec.transport?.extra?.let { extra ->
                        runCatching { Json.parseToJsonElement(extra) }.getOrNull()?.let { put("extra", it) }
                    }
                })
            }
            if (security == "reality") {
                put("realitySettings", buildJsonObject {
                    put("show", false)
                    spec.tls?.sni?.let { put("serverName", it) }
                    spec.tls?.realityPublicKey?.let { put("publicKey", it) }
                    spec.tls?.realityShortId?.let { put("shortId", it) }
                    put("fingerprint", spec.tls?.fingerprint?.ifEmpty { null } ?: "chrome")
                })
            } else if (security == "tls") {
                put("tlsSettings", buildJsonObject {
                    spec.tls?.sni?.let { put("serverName", it) }
                    if (spec.tls?.insecure == true) put("allowInsecure", true)
                    spec.tls?.fingerprint?.let { put("fingerprint", it) }
                })
            }
        })
    }
}
