package app.phantom.config.parse

import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.config.model.Tls
import app.phantom.config.model.Tuic

/** `tuic://uuid:password@host:port?congestion_control=...&udp_relay_mode=...&sni=...#name`. Always TLS. */
internal object TuicParser {
    fun parse(link: String): ServerSpec? {
        val parsed = parseUrl(link) ?: return null
        if (parsed.scheme != "tuic") return null
        val uuid = parsed.username
        if (uuid.isEmpty() || parsed.host.isEmpty()) return null

        return ServerSpec(
            protocol = "tuic",
            name = parsed.fragment ?: "",
            address = parsed.host,
            port = parsed.port ?: 443,
            core = CoreKind.SINGBOX,
            uuid = uuid,
            password = parsed.password ?: "",
            tls = Tls(security = "tls", sni = parsed.query["sni"]?.ifEmpty { null }),
            tuic = Tuic(
                congestion = parsed.query["congestion_control"]?.ifEmpty { null },
                udpRelayMode = parsed.query["udp_relay_mode"]?.ifEmpty { null },
            ),
        )
    }
}
