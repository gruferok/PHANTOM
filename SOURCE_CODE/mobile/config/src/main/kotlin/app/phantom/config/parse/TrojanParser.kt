package app.phantom.config.parse

import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.config.model.Tls

/** `trojan://password@host:port?...`. Trojan is meaningless without TLS, so it's always on. */
internal object TrojanParser {
    fun parse(link: String): ServerSpec? {
        val parsed = parseUrl(link) ?: return null
        if (parsed.scheme != "trojan") return null
        val password = parsed.username
        if (password.isEmpty() || parsed.host.isEmpty()) return null

        val transport = transportFromQuery(parsed.query)
        val tls = tlsFromQuery(parsed.query) ?: Tls(security = "tls")

        return ServerSpec(
            protocol = "trojan",
            name = parsed.fragment ?: "",
            address = parsed.host,
            port = parsed.port ?: 443,
            core = CoreKind.SINGBOX,
            password = password,
            transport = transport,
            tls = tls,
        )
    }
}
