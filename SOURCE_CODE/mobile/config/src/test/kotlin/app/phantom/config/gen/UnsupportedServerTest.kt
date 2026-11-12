package app.phantom.config.gen

import app.phantom.config.parse.LinkParser
import app.phantom.config.parse.ParseResult
import app.phantom.config.route.RouteSpec
import app.phantom.config.route.RuleSpec
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test

// Review fix round 1: sing-box 1.13+ removed the WireGuard outbound (it's now a top-level
// endpoints[] construct); controller ruling is that WireGuard isn't supported in v1.
class UnsupportedServerTest {
    private fun spec(f: String) = (LinkParser.parse(javaClass.getResource("/links/$f")!!.readText().trim()) as ParseResult.Ok).spec
    private val wireguardServer = spec("wireguard.txt")

    @Test fun generateThrowsForWireguardServer() {
        val input = GenerateInput(wireguardServer, RouteSpec(rules = emptyList()), CoreSettings(), emptyMap(), emptyMap(), "app.phantom.mobile")
        try {
            ConfigGenerator.generate(input)
            fail("expected UnsupportedServerException")
        } catch (e: UnsupportedServerException) {
            assertEquals("WireGuard не поддерживается в этой версии", e.message)
        }
    }

    @Test fun probeForThrowsForWireguardServer() {
        try {
            ConfigGenerator.probeFor(wireguardServer)
            fail("expected UnsupportedServerException")
        } catch (e: UnsupportedServerException) {
            assertEquals("WireGuard не поддерживается в этой версии", e.message)
        }
    }

    @Test fun ruleToWireguardServerIsSkippedWithWarning() {
        val mainServer = spec("hy2.txt")
        val route = RouteSpec(rules = listOf(RuleSpec(domain = listOf("x.com"), outbound = "server:9")))
        val input = GenerateInput(mainServer, route, CoreSettings(), emptyMap(), mapOf(9L to wireguardServer), "app.phantom.mobile")

        val c = ConfigGenerator.generate(input)

        assertTrue(c.warnings.any { "9" in it })
    }
}
