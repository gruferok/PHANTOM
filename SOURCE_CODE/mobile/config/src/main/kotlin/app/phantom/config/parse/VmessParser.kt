package app.phantom.config.parse

import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.config.model.Tls
import app.phantom.config.model.Transport
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.jsonObject

/** `vmess://` + base64(JSON) — the v2rayN "N" format, which is what real subscriptions use. */
internal object VmessParser {
    fun parse(link: String): ServerSpec? {
        if (!link.startsWith("vmess://", ignoreCase = true)) return null
        // Some subscription tools append a URL fragment after the base64 payload. It is not
        // part of the JSON and must not make an otherwise valid VMess link undecodable.
        val payload = link.substring("vmess://".length).substringBefore('#')
        val decoded = decodeBase64(payload) ?: return null
        val obj = try {
            Json.parseToJsonElement(decoded).jsonObject
        } catch (e: Exception) {
            return null
        }

        fun field(key: String): String? = (obj[key] as? JsonPrimitive)?.content?.takeIf { it.isNotEmpty() }

        val uuid = field("id") ?: return null
        val address = field("add") ?: return null
        val port = field("port")?.toIntOrNull()?.takeIf { it in 1..65535 } ?: return null
        if (uuid.isEmpty() || address.isEmpty()) return null

        var net = field("net") ?: "tcp"
        if (net == "h2" || field("type") == "http") net = "http"
        if (net.isEmpty() || net == "raw") net = "tcp"

        val tlsStr = field("tls")
        val tls = if (tlsStr == "tls") Tls(security = "tls", sni = field("sni")) else null

        return ServerSpec(
            protocol = "vmess",
            name = field("ps") ?: "",
            address = address,
            port = port,
            core = CoreKind.SINGBOX,
            uuid = uuid,
            alterId = field("aid")?.toIntOrNull() ?: 0,
            security = field("scy"),
            transport = Transport(type = net, host = field("host"), path = field("path")),
            tls = tls,
        )
    }
}
