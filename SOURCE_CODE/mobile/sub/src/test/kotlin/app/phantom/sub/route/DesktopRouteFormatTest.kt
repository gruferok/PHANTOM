package app.phantom.sub.route

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** Direct coverage of `default_outbound` -> `final` mapping and `action: "bypass"` handling
 * (fix round 1, IMPORTANT #2) — `LinkImporterTest`/`RemoteRouteUpdaterTest` exercise this class
 * indirectly through a full profile; these go straight at it. */
class DesktopRouteFormatTest {
    private fun profileJson(defaultOutbound: String, rules: String = "[]") =
        """{"kind":"throne-route-profile","v":1,"name":"P","default_outbound":"$defaultOutbound","rules":$rules}"""

    @Test fun directDefaultOutboundStaysDirect() {
        val profile = DesktopRouteFormat.parse(profileJson("direct")).getOrThrow()
        assertEquals("direct", profile.final)
        assertTrue(profile.skipped.isEmpty())
    }

    @Test fun zapretDefaultOutboundBecomesDirect() {
        // zapret deforms packets on the way out but still exits directly (isDirectLikeOutbound,
        // RouteRule.h) - same as "direct" from the phone's point of view, no note needed.
        val profile = DesktopRouteFormat.parse(profileJson("zapret")).getOrThrow()
        assertEquals("direct", profile.final)
        assertTrue(profile.skipped.isEmpty())
    }

    @Test fun proxyDefaultOutboundStaysProxy() {
        val profile = DesktopRouteFormat.parse(profileJson("proxy")).getOrThrow()
        assertEquals("proxy", profile.final)
        assertTrue(profile.skipped.isEmpty())
    }

    @Test fun blockDefaultOutboundFallsBackToProxyWithSkippedNote() {
        val profile = DesktopRouteFormat.parse(profileJson("block")).getOrThrow()
        assertEquals("proxy", profile.final)
        assertEquals(listOf("final block: not available on the phone, proxy is used instead"), profile.skipped)
    }

    @Test fun warpBypassDefaultOutboundFallsBackToProxyWithSkippedNote() {
        val profile = DesktopRouteFormat.parse(profileJson("warp-bypass")).getOrThrow()
        assertEquals("proxy", profile.final)
        assertEquals(listOf("final warp-bypass: not available on the phone, proxy is used instead"), profile.skipped)
    }

    @Test fun unrecognizedDefaultOutboundFallsBackToProxyWithSkippedNote() {
        val profile = DesktopRouteFormat.parse(profileJson("unknown")).getOrThrow()
        assertEquals("proxy", profile.final)
        assertEquals(listOf("final unknown: not available on the phone, proxy is used instead"), profile.skipped)
    }

    @Test fun bypassActionWithFixedOutboundIsTreatedLikeRoute() {
        val rules = """[{"name":"b","domain":["a.com"],"action":"bypass","outbound":"direct"}]"""
        val profile = DesktopRouteFormat.parse(profileJson("proxy", rules)).getOrThrow()
        assertEquals(1, profile.rules.size)
        assertTrue(profile.skipped.isEmpty())
        assertEquals("route", profile.rules[0].action)
        assertEquals("direct", profile.rules[0].outbound)
    }

    @Test fun bypassActionWithUnsupportedOutboundIsSkippedLikeRoute() {
        val rules = """[{"name":"b","domain":["a.com"],"action":"bypass","outbound":"Named Profile"}]"""
        val profile = DesktopRouteFormat.parse(profileJson("proxy", rules)).getOrThrow()
        assertTrue(profile.rules.isEmpty())
        assertEquals(1, profile.skipped.size)
        assertTrue(profile.skipped[0].contains("Named Profile"))
    }
}
