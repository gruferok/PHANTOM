package app.phantom.config.parse

import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec

/**
 * `vless://uuid@host:port?...`. Core routing per spec 7.1: everything sing-box supports (raw/tcp,
 * ws, grpc, httpupgrade, with none/tls/reality and flow) stays on sing-box; only xhttp (and other
 * Xray-only transports) goes to Xray.
 */
internal object VlessParser {
    private val xrayOnlyTransports = setOf("xhttp")

    fun parse(link: String): ServerSpec? {
        val parsed = parseUrl(link) ?: return null
        if (parsed.scheme != "vless") return null
        val uuid = parsed.username
        if (uuid.isEmpty() || parsed.host.isEmpty()) return null

        val transport = transportFromQuery(parsed.query)
        val tls = tlsFromQuery(parsed.query)
        val core = if (transport.type in xrayOnlyTransports) CoreKind.XRAY else CoreKind.SINGBOX

        return ServerSpec(
            protocol = "vless",
            name = parsed.fragment ?: "",
            address = parsed.host,
            port = parsed.port ?: 443,
            core = core,
            uuid = uuid,
            flow = parsed.query["flow"]?.ifEmpty { null },
            transport = transport,
            tls = tls,
        )
    }
}
