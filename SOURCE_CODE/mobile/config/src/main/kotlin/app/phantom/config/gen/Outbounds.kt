package app.phantom.config.gen

import app.phantom.config.model.ServerSpec
import app.phantom.config.model.Tls
import app.phantom.config.model.Transport
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonObjectBuilder
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.add
import kotlinx.serialization.json.put

/** Builds sing-box outbound JSON: the real per-protocol outbound plus the fixed synthetic ones. */
internal object Outbounds {
    fun build(spec: ServerSpec, tag: String): JsonObject = when (spec.protocol) {
        "vless" -> buildJsonObject {
            put("type", "vless"); put("tag", tag)
            put("server", spec.address); put("server_port", spec.port)
            put("uuid", spec.uuid ?: "")
            spec.flow?.let { put("flow", it) }
            putTls(spec.tls)
            putTransport(spec.transport)
        }
        "vmess" -> buildJsonObject {
            put("type", "vmess"); put("tag", tag)
            put("server", spec.address); put("server_port", spec.port)
            put("uuid", spec.uuid ?: "")
            put("security", spec.security ?: "auto")
            put("alter_id", spec.alterId ?: 0)
            putTls(spec.tls)
            putTransport(spec.transport)
        }
        "trojan" -> buildJsonObject {
            put("type", "trojan"); put("tag", tag)
            put("server", spec.address); put("server_port", spec.port)
            put("password", spec.password ?: "")
            putTls(spec.tls)
            putTransport(spec.transport)
        }
        "shadowsocks" -> buildJsonObject {
            put("type", "shadowsocks"); put("tag", tag)
            put("server", spec.address); put("server_port", spec.port)
            put("method", spec.method ?: "")
            put("password", spec.password ?: "")
        }
        "hysteria2" -> buildJsonObject {
            put("type", "hysteria2"); put("tag", tag)
            put("server", spec.address); put("server_port", spec.port)
            put("password", spec.password ?: "")
            spec.hysteria?.let { h ->
                h.upMbps?.let { put("up_mbps", it) }
                h.downMbps?.let { put("down_mbps", it) }
                if (!h.obfsType.isNullOrEmpty()) {
                    put("obfs", buildJsonObject {
                        put("type", h.obfsType)
                        put("password", h.obfsPassword ?: "")
                    })
                }
            }
            putTls(spec.tls, mustTls = true)
        }
        "tuic" -> buildJsonObject {
            put("type", "tuic"); put("tag", tag)
            put("server", spec.address); put("server_port", spec.port)
            put("uuid", spec.uuid ?: ""); put("password", spec.password ?: "")
            spec.tuic?.congestion?.let { put("congestion_control", it) }
            spec.tuic?.udpRelayMode?.let { put("udp_relay_mode", it) }
            putTls(spec.tls, mustTls = true)
        }
        // "wireguard" has no branch here: sing-box 1.13+ moved WireGuard to a top-level
        // endpoints[] construct, not an outbound. ConfigGenerator.generate()/probeFor() throw
        // UnsupportedServerException before this function is ever called for one, and
        // Rules.build() skips a rule that routes to a WireGuard server with a warning.
        else -> buildJsonObject {
            put("type", spec.protocol); put("tag", tag)
            put("server", spec.address); put("server_port", spec.port)
        }
    }

    fun slot(target: String): JsonObject = buildJsonObject {
        put("type", "phantom-slot"); put("tag", "proxy"); put("target", target)
    }

    fun direct(): JsonObject = buildJsonObject { put("type", "direct"); put("tag", "direct") }

    fun block(): JsonObject = buildJsonObject { put("type", "block"); put("tag", "block") }

    private fun JsonObjectBuilder.putTls(tls: Tls?, mustTls: Boolean = false) {
        if (tls == null && !mustTls) return
        val t = tls ?: Tls(security = "tls")
        put("tls", buildJsonObject {
            put("enabled", true)
            t.sni?.let { put("server_name", it) }
            if (t.insecure) put("insecure", true)
            if (t.alpn.isNotEmpty()) put("alpn", buildJsonArray { t.alpn.forEach { add(it) } })
            if (t.security == "reality") {
                put("reality", buildJsonObject {
                    put("enabled", true)
                    t.realityPublicKey?.let { put("public_key", it) }
                    t.realityShortId?.let { put("short_id", it) }
                })
                put("utls", buildJsonObject {
                    put("enabled", true)
                    put("fingerprint", t.fingerprint?.ifEmpty { null } ?: "chrome")
                })
            } else if (!t.fingerprint.isNullOrEmpty()) {
                put("utls", buildJsonObject { put("enabled", true); put("fingerprint", t.fingerprint) })
            }
        })
    }

    private fun JsonObjectBuilder.putTransport(transport: Transport?) {
        if (transport == null || transport.type.isEmpty() || transport.type == "tcp") return
        put("transport", buildJsonObject {
            put("type", transport.type)
            when (transport.type) {
                "ws" -> {
                    put("path", transport.path ?: "/")
                    if (!transport.host.isNullOrEmpty()) {
                        put("headers", buildJsonObject { put("Host", transport.host) })
                    }
                }
                "grpc" -> put("service_name", transport.serviceName ?: "")
                "http" -> {
                    if (!transport.host.isNullOrEmpty()) put("host", buildJsonArray { add(transport.host) })
                    put("path", transport.path ?: "/")
                }
                "httpupgrade" -> {
                    if (!transport.host.isNullOrEmpty()) put("host", transport.host)
                    put("path", transport.path ?: "/")
                }
            }
        })
    }
}
