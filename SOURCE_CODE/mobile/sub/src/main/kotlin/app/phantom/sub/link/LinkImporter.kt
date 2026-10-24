package app.phantom.sub.link

import app.phantom.sub.bundle.BundleCodec
import app.phantom.sub.bundle.BundleRouteProfile
import app.phantom.sub.bundle.decodeBase64Text
import app.phantom.sub.route.DesktopRouteFormat

private const val BUNDLE_PREFIX = "phantom://bundle/"
private const val ADDSUB_PREFIX = "phantom://addsub/"
private const val ROUTE_PREFIX = "phantom://route/"
private const val REMOTE_ROUTE_PREFIX = "phantom://remoteroute/"
private const val PHANTOM_SCHEME_PREFIX = "phantom://"

/** Share-link schemes [app.phantom.config.parse.LinkParser] understands (spec 7.1). */
private val SERVER_LINK_SCHEMES = setOf("vless", "vmess", "trojan", "ss", "hysteria2", "hy2", "tuic", "wireguard")

/** One `phantom://remoteroute/…` entry: [url] with any `#fragment` stripped (that's the remote
 * profile's own name, not part of the URL to fetch), [name] the fallback name to show until the
 * fetched profile supplies its own — the fragment if there was one, else the URL's host, mirroring
 * `RouteProfile::FromRemoteRoutesLink` (`src/database/entities/RouteProfile.cpp:505-511`). */
data class RemoteRouteEntry(val url: String, val name: String)

/** What pasted/scanned/opened text turns out to be (spec 9.1). */
sealed interface LinkImport {
    data class Bundle(val b: app.phantom.sub.bundle.Bundle) : LinkImport
    data class Sub(val url: String, val name: String?) : LinkImport
    data class Route(val profile: BundleRouteProfile) : LinkImport
    data class RemoteRoutes(val entries: List<RemoteRouteEntry>) : LinkImport
    data class Servers(val links: List<String>) : LinkImport
    data class Unknown(val reason: String) : LinkImport
}

/**
 * Classifies text handed to PHANTOM Mobile from the clipboard, a `*.phantom`/`text/plain`
 * `VIEW`/`SEND` intent, or a scanned QR code (spec 9.1). Never throws: anything unrecognized
 * comes back as [LinkImport.Unknown] rather than failing the caller.
 */
object LinkImporter {
    fun classify(text: String): LinkImport {
        val trimmed = text.trim()
        if (trimmed.isEmpty()) return LinkImport.Unknown("empty input")

        if (trimmed.startsWith(BUNDLE_PREFIX, ignoreCase = true)) {
            return BundleCodec.decode(trimmed).toLinkImport(LinkImport::Bundle)
        }
        if (trimmed.startsWith(ADDSUB_PREFIX, ignoreCase = true)) {
            return classifyAddSub(trimmed)
        }
        if (trimmed.startsWith(ROUTE_PREFIX, ignoreCase = true)) {
            return DesktopRouteFormat.parse(trimmed).toLinkImport(LinkImport::Route)
        }
        if (trimmed.startsWith(REMOTE_ROUTE_PREFIX, ignoreCase = true)) {
            return classifyRemoteRoutes(trimmed)
        }
        if (trimmed.startsWith(PHANTOM_SCHEME_PREFIX, ignoreCase = true)) {
            return LinkImport.Unknown("unrecognized phantom:// link")
        }

        // Not a phantom:// deep link: a *.phantom file or pasted bundle is bare JSON.
        BundleCodec.decode(trimmed).getOrNull()?.let { return LinkImport.Bundle(it) }

        val lines = trimmed.lineSequence().map { it.trim() }.filter { it.isNotEmpty() }.toList()
        if (lines.isNotEmpty() && lines.all(::isServerLink)) {
            return LinkImport.Servers(lines)
        }
        if (lines.size == 1 && isHttpUrl(lines[0])) {
            return LinkImport.Sub(lines[0], null)
        }

        return LinkImport.Unknown("unrecognized input")
    }

    private fun classifyAddSub(text: String): LinkImport {
        val payload = text.substring(ADDSUB_PREFIX.length)
        val decoded = decodeBase64Text(payload) ?: return LinkImport.Unknown("addsub payload is not base64")
        val url = decoded.substringBefore('#').trim()
        val name = decoded.substringAfter('#', "").trim().ifEmpty { null }
        if (url.isEmpty()) return LinkImport.Unknown("addsub payload has no URL")
        return LinkImport.Sub(url, name)
    }

    private fun classifyRemoteRoutes(text: String): LinkImport {
        val payload = text.substring(REMOTE_ROUTE_PREFIX.length)
        val decoded = decodeBase64Text(payload) ?: payload
        val entries = decoded.lineSequence()
            .map { it.trim() }
            .filter { it.isNotEmpty() }
            .mapNotNull(::toRemoteRouteEntry)
            .toList()
        return if (entries.isNotEmpty()) LinkImport.RemoteRoutes(entries) else LinkImport.Unknown("remoteroute payload has no URLs")
    }

    /** Null for a line that isn't an `http(s)://` URL — skipped, same as the desktop
     * (`FromRemoteRoutesLink`). The fragment (if any) becomes [RemoteRouteEntry.name] and is
     * stripped from the URL itself (it isn't part of what gets fetched); no fragment falls back
     * to the URL's host. */
    private fun toRemoteRouteEntry(line: String): RemoteRouteEntry? {
        if (!isHttpUrl(line)) return null
        val hashIdx = line.indexOf('#')
        val url = if (hashIdx >= 0) line.substring(0, hashIdx) else line
        val fragment = if (hashIdx >= 0) line.substring(hashIdx + 1) else ""
        val name = fragment.ifEmpty { hostOf(url) }
        return RemoteRouteEntry(url, name)
    }

    private fun hostOf(url: String): String = try {
        java.net.URI(url).host ?: ""
    } catch (e: Exception) {
        ""
    }

    private fun isServerLink(s: String): Boolean = s.substringBefore("://", "").lowercase() in SERVER_LINK_SCHEMES

    private fun isHttpUrl(s: String): Boolean =
        s.startsWith("http://", ignoreCase = true) || s.startsWith("https://", ignoreCase = true)

    private fun <T> Result<T>.toLinkImport(onSuccess: (T) -> LinkImport): LinkImport =
        fold(onSuccess = onSuccess, onFailure = { LinkImport.Unknown(it.message ?: "invalid input") })
}
