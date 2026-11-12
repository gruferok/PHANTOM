package app.phantom.config.parse

import app.phantom.config.model.ServerSpec
import app.phantom.config.model.Tls
import app.phantom.config.model.Transport
import java.util.Base64

sealed interface ParseResult {
    data class Ok(val spec: ServerSpec, val link: String) : ParseResult
    data class Failed(val link: String, val reason: String) : ParseResult
}

/**
 * Thrown by [LinkParser.parseBody] when the whole subscription body looks like an HTML page
 * (e.g. an expired-session or error page) rather than a link list. Task 8 catches this to report
 * "the subscription format isn't supported" instead of silently reporting zero links.
 */
class ParseBodyException(reason: String) : Exception(reason)

object LinkParser {
    /** Parses a single share link. Never throws: unsupported schemes and malformed links come back as [ParseResult.Failed]. */
    fun parse(link: String): ParseResult {
        val trimmed = link.trim()
        if (trimmed.isEmpty()) return ParseResult.Failed(link, "empty link")
        val scheme = trimmed.substringBefore("://", "").lowercase()
        if (scheme.isEmpty()) return ParseResult.Failed(link, "no scheme")
        return try {
            val spec = parseByScheme(scheme, trimmed)
                ?: return ParseResult.Failed(link, "unsupported or malformed $scheme link")
            ParseResult.Ok(spec, trimmed)
        } catch (e: Exception) {
            ParseResult.Failed(link, e.message ?: (e::class.simpleName ?: "parse error"))
        }
    }

    private fun parseByScheme(scheme: String, link: String): ServerSpec? = when (scheme) {
        "vless" -> VlessParser.parse(link)
        "vmess" -> VmessParser.parse(link)
        "trojan" -> TrojanParser.parse(link)
        "ss" -> ShadowsocksParser.parse(link)
        "hysteria2", "hy2" -> Hysteria2Parser.parse(link)
        "tuic" -> TuicParser.parse(link)
        "wireguard" -> WireGuardParser.parse(link)
        else -> null
    }

    /**
     * Parses a subscription body: one link per line. If the whole body is base64 (standard or
     * url-safe, padded or not) it is decoded first. Blank lines and `//`/`#` comments are
     * skipped silently; everything else is parsed and reported, good or bad, so callers can show
     * "N links not parsed" without losing any silently.
     */
    fun parseBody(body: String): List<ParseResult> {
        val text = decodeBodyIfBase64(body)
        if (looksLikeHtml(text)) throw ParseBodyException("html")
        return text.lineSequence()
            .map { it.trim() }
            .filter { it.isNotEmpty() }
            .filterNot { it.startsWith("//") || it.startsWith("#") }
            .map { parse(it) }
            .toList()
    }

    private fun looksLikeHtml(text: String): Boolean {
        val head = text.trimStart().lowercase()
        return head.startsWith("<html") || head.startsWith("<!doctype")
    }

    private val base64BodyAlphabet = Regex("^[A-Za-z0-9+/\\-_]*={0,2}$")

    private fun decodeBodyIfBase64(raw: String): String {
        val compact = raw.filterNot { it.isWhitespace() }
        if (compact.length < 8 || !base64BodyAlphabet.matches(compact)) return raw
        return decodeBase64(compact) ?: raw
    }
}

/** Decodes standard or url-safe base64, with or without `=` padding. Returns null if it isn't valid base64. */
internal fun decodeBase64(s: String): String? {
    val core = s.trimEnd('=').replace('-', '+').replace('_', '/')
    if (core.isEmpty()) return null
    val padded = core + "=".repeat((4 - core.length % 4) % 4)
    return try {
        String(Base64.getDecoder().decode(padded), Charsets.UTF_8)
    } catch (e: IllegalArgumentException) {
        null
    }
}

/** A share link broken into its `scheme://user[:pass]@host[:port]?query#fragment` parts, all values percent-decoded. */
internal data class ParsedUrl(
    val scheme: String,
    val username: String,
    val password: String?,
    val host: String,
    val port: Int?,
    val query: Map<String, String>,
    val fragment: String?,
)

private fun parsePort(value: String): Int? =
    value.toIntOrNull()?.takeIf { it in 1..65535 }

private fun isIpv6Literal(value: String): Boolean {
    if (!value.contains(':')) return false
    // A colon makes InetAddress parse a numeric IPv6 literal rather than perform a DNS hostname
    // lookup. Do not use this helper for ordinary hostnames.
    return try {
        java.net.InetAddress.getByName(value) is java.net.Inet6Address
    } catch (e: java.net.UnknownHostException) {
        false
    }
}

/** Minimal share-link parser: query values keep the first occurrence of a repeated key, like Qt's QUrlQuery. */
internal fun parseUrl(link: String): ParsedUrl? {
    val schemeSep = link.indexOf("://")
    if (schemeSep < 0) return null
    val scheme = link.substring(0, schemeSep).lowercase()
    var rest = link.substring(schemeSep + 3)

    val fragment = if (rest.contains('#')) percentDecode(rest.substringAfter('#')) else null
    rest = rest.substringBefore('#')

    val rawQuery = rest.substringAfter('?', "")
    rest = rest.substringBefore('?')

    // No format parsed here puts anything meaningful in the URL path, so anything after the
    // first '/' in the authority is ignored.
    val authority = rest.substringBefore('/')

    val atIdx = authority.lastIndexOf('@')
    val userInfo = if (atIdx >= 0) authority.substring(0, atIdx) else ""
    val hostPort = if (atIdx >= 0) authority.substring(atIdx + 1) else authority

    var username = ""
    var password: String? = null
    if (userInfo.isNotEmpty()) {
        val colon = userInfo.indexOf(':')
        if (colon >= 0) {
            username = percentDecode(userInfo.substring(0, colon))
            password = percentDecode(userInfo.substring(colon + 1))
        } else {
            username = percentDecode(userInfo)
        }
    }

    var host = hostPort
    var port: Int? = null
    if (host.startsWith("[")) {
        // IPv6 literal, e.g. [::1]:443. A bracketed host must end at ']' or carry
        // nothing after it except a valid port; silently accepting a malformed suffix
        // used to turn a bad link into a connection to a different/default endpoint.
        val end = host.indexOf(']')
        if (end <= 1) return null
        val afterBracket = host.substring(end + 1)
        host = host.substring(1, end)
        if (!isIpv6Literal(host)) return null
        if (afterBracket.isNotEmpty()) {
            if (!afterBracket.startsWith(":")) return null
            port = parsePort(afterBracket.substring(1)) ?: return null
        }
    } else {
        val colonIdx = host.lastIndexOf(':')
        if (colonIdx >= 0) {
            // IPv6 literals must be bracketed. More than one colon is not a host:port
            // authority and accepting it produced nonsense hosts and ports.
            if (host.indexOf(':') != colonIdx) return null
            port = parsePort(host.substring(colonIdx + 1)) ?: return null
            host = host.substring(0, colonIdx)
        }
    }
    if (host.isEmpty() || host.contains('[') || host.contains(']') || host.any { it.isWhitespace() }) return null

    val query = LinkedHashMap<String, String>()
    if (rawQuery.isNotEmpty()) {
        for (pair in rawQuery.split('&')) {
            if (pair.isEmpty()) continue
            val eq = pair.indexOf('=')
            val key = percentDecode(if (eq >= 0) pair.substring(0, eq) else pair)
            val value = percentDecode(if (eq >= 0) pair.substring(eq + 1) else "")
            if (!query.containsKey(key)) query[key] = value
        }
    }

    return ParsedUrl(scheme, username, password, host, port, query, fragment)
}

/** The charset-*name* overload on purpose: `decode(String, Charset)` exists only from Android 13
 * (API 33). This module compiles against JDK 21, so nothing flags it, and on Android 12 every link
 * parse died with NoSuchMethodError (an Error, which the catch below doesn't take). */
internal fun percentDecode(s: String): String =
    try {
        java.net.URLDecoder.decode(s.replace("+", "%2B"), "UTF-8")
    } catch (e: Exception) {
        s
    }

/** Shared VLESS/VMess/Trojan transport parsing: `type=raw`/no `type` both normalise to `tcp`. */
internal fun transportFromQuery(query: Map<String, String>): Transport {
    var type = query["type"] ?: ""
    if (type.isEmpty() || type == "raw") type = "tcp"
    if (type == "h2") type = "http"
    if (type == "tcp" && query["headerType"] == "http") type = "http"
    return Transport(
        type = type,
        path = query["path"]?.ifEmpty { null },
        host = query["host"]?.ifEmpty { null },
        serviceName = query["serviceName"]?.ifEmpty { null },
        mode = query["mode"]?.ifEmpty { null },
        extra = query["extra"]?.ifEmpty { null },
    )
}

/** Shared VLESS/VMess/Trojan TLS parsing. Returns null when `security` is absent/none (no TLS at all). */
internal fun tlsFromQuery(query: Map<String, String>): Tls? {
    val sec = query["security"] ?: ""
    if (sec.isEmpty() || sec == "none" || sec == "0" || sec == "false") return null
    val security = if (sec == "reality") "reality" else "tls"
    val sni = query["sni"]?.ifEmpty { null } ?: query["peer"]?.ifEmpty { null }
    val alpn = query["alpn"]?.split(",")?.map { it.trim() }?.filter { it.isNotEmpty() } ?: emptyList()
    val insecure = query["allowInsecure"] == "true" || query["allowInsecure"] == "1" ||
        query["allow_insecure"] == "true" || query["insecure"] == "true"
    return Tls(
        security = security,
        sni = sni,
        alpn = alpn,
        fingerprint = query["fp"]?.ifEmpty { null },
        insecure = insecure,
        realityPublicKey = if (security == "reality") query["pbk"]?.ifEmpty { null } else null,
        realityShortId = if (security == "reality") query["sid"]?.ifEmpty { null } else null,
        spiderX = if (security == "reality") query["spx"]?.ifEmpty { null } else null,
    )
}
