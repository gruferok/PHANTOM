package app.phantom.config.parse

import app.phantom.config.model.CoreKind
import app.phantom.config.model.Hysteria
import app.phantom.config.model.ServerSpec
import app.phantom.config.model.Tls

/** `hysteria2://password@host:port?sni=...&obfs=salamander&obfs-password=...#name` (`hy2://` is an alias). Always TLS. */
internal object Hysteria2Parser {
    fun parse(link: String): ServerSpec? {
        val parsed = parseUrl(link) ?: return null
        if (parsed.scheme != "hysteria2" && parsed.scheme != "hy2") return null
        val password = if (!parsed.password.isNullOrEmpty()) "${parsed.username}:${parsed.password}" else parsed.username
        if (password.isEmpty() || parsed.host.isEmpty()) return null

        return ServerSpec(
            protocol = "hysteria2",
            name = parsed.fragment ?: "",
            address = parsed.host,
            port = parsed.port ?: 443,
            core = CoreKind.SINGBOX,
            password = password,
            tls = Tls(security = "tls", sni = parsed.query["sni"]?.ifEmpty { null }),
            hysteria = Hysteria(
                obfsType = parsed.query["obfs"]?.ifEmpty { null },
                obfsPassword = parsed.query["obfs-password"]?.ifEmpty { null },
            ),
        )
    }
}
