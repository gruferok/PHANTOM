package app.phantom.config.parse

import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec

/**
 * `ss://` in SIP002 form: `base64url(method:password)@host:port` (traditional), or the 2022
 * form where the method is plain in the userinfo and the password sits in the password slot.
 */
internal object ShadowsocksParser {
    fun parse(link: String): ServerSpec? {
        val parsed = parseUrl(link) ?: return null
        if (parsed.scheme != "ss") return null

        val method: String
        val password: String
        if (parsed.password.isNullOrEmpty()) {
            val decoded = decodeBase64(parsed.username) ?: return null
            val idx = decoded.indexOf(':')
            if (idx < 0) return null
            method = decoded.substring(0, idx)
            password = decoded.substring(idx + 1)
        } else {
            method = parsed.username
            password = parsed.password
        }
        if (parsed.host.isEmpty() || method.isEmpty() || password.isEmpty()) return null

        return ServerSpec(
            protocol = "shadowsocks",
            name = parsed.fragment ?: "",
            address = parsed.host,
            port = parsed.port ?: 8388,
            core = CoreKind.SINGBOX,
            method = method,
            password = password,
        )
    }
}
