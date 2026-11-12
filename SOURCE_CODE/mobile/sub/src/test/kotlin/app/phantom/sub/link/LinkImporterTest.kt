package app.phantom.sub.link

import app.phantom.sub.bundle.Bundle
import app.phantom.sub.bundle.BundleCodec
import java.util.Base64
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class LinkImporterTest {
    private fun b64(s: String) = Base64.getEncoder().encodeToString(s.toByteArray(Charsets.UTF_8))

    @Test fun classifyAllLinkKinds() {
        assertTrue(LinkImporter.classify("phantom://addsub/" + b64("https://x/sub#Имя")) is LinkImport.Sub)
        assertTrue(LinkImporter.classify("https://x/sub") is LinkImport.Sub)
        assertTrue(LinkImporter.classify("vless://user@host:443\nhy2://user2@host2:443") is LinkImport.Servers)
        assertTrue(LinkImporter.classify("phantom://bogus/x") is LinkImport.Unknown)
    }

    @Test fun addSubCarriesUrlAndName() {
        val result = LinkImporter.classify("phantom://addsub/" + b64("https://x/sub#Имя")) as LinkImport.Sub
        assertEquals("https://x/sub", result.url)
        assertEquals("Имя", result.name)
    }

    @Test fun addSubWithoutNameHasNullName() {
        val result = LinkImporter.classify("phantom://addsub/" + b64("https://x/sub")) as LinkImport.Sub
        assertEquals("https://x/sub", result.url)
        assertNull(result.name)
    }

    @Test fun singleServerLinkIsServersWithOneEntry() {
        val result = LinkImporter.classify("vless://user@host:443?type=tcp") as LinkImport.Servers
        assertEquals(1, result.links.size)
    }

    @Test fun bundleDeepLinkRoundTripsToBundle() {
        val b = Bundle(version = 1, exportedAt = "2026-09-23T12:00:00Z")
        val result = LinkImporter.classify(BundleCodec.encode(b))
        assertTrue(result is LinkImport.Bundle)
        assertEquals(b, (result as LinkImport.Bundle).b)
    }

    @Test fun rawBundleJsonIsBundle() {
        val json = """{"version": 1, "exportedAt": "2026-09-23T12:00:00Z"}"""
        assertTrue(LinkImporter.classify(json) is LinkImport.Bundle)
    }

    @Test fun routeDeepLinkParsesSupportedRulesAndSkipsTheRest() {
        // Hand-built from RouteProfile::ToShareObject's format (RouteProfile.cpp:386-400) — see
        // that file and mobile/sub/src/test/resources/route-link.txt's own construction.
        val link = javaClass.getResource("/route-link.txt")!!.readText().trim()
        val result = LinkImporter.classify(link)
        assertTrue(result is LinkImport.Route)
        val profile = (result as LinkImport.Route).profile
        assertEquals("PC Profile", profile.name)
        assertEquals("direct", profile.final)
        assertEquals(4, profile.rules.size) // 6 rules minus process_path_regex and a named-profile outbound
        assertEquals(2, profile.skipped.size)
        assertTrue(profile.skipped.any { it.contains("process_path_regex") })
        assertTrue(profile.skipped.any { it.contains("My Custom Chain") })
    }

    @Test fun remoteRouteDeepLinkCarriesUrlsWithFallbackNames() {
        val payload = b64("https://x/route1.json#CustomName\nhttps://y.example.com/route2.json")
        val result = LinkImporter.classify("phantom://remoteroute/$payload")
        assertTrue(result is LinkImport.RemoteRoutes)
        val entries = (result as LinkImport.RemoteRoutes).entries
        assertEquals(2, entries.size)
        // fragment is the name and is stripped off the URL itself — it's not part of what gets fetched
        assertEquals(RemoteRouteEntry("https://x/route1.json", "CustomName"), entries[0])
        // no fragment -> the host is the fallback name
        assertEquals(RemoteRouteEntry("https://y.example.com/route2.json", "y.example.com"), entries[1])
    }

    @Test fun remoteRouteDeepLinkSkipsNonHttpLines() {
        val payload = b64("not-a-url\nftp://x/y\nhttps://x/route1.json")
        val result = LinkImporter.classify("phantom://remoteroute/$payload")
        assertTrue(result is LinkImport.RemoteRoutes)
        assertEquals(1, (result as LinkImport.RemoteRoutes).entries.size)
    }

    @Test fun blankInputIsUnknown() {
        assertTrue(LinkImporter.classify("   ") is LinkImport.Unknown)
    }
}
