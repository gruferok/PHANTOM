package app.phantom.service

import app.phantom.config.gen.CoreSettings
import app.phantom.config.gen.GenerateInput
import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.config.model.Tls
import app.phantom.config.model.Transport
import app.phantom.config.route.RouteSpec
import app.phantom.config.route.RuleSpec
import app.phantom.coreapi.ProbeOutbound
import kotlinx.coroutines.test.runTest
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class CoreControllerTest {

    /** Records each call as "start:<id>", "swap:<id>", "stop"; the id is the N of the "srvN" address. */
    private class FakeStarter(
        private val startError: String? = null,
        private val swapError: String? = null,
    ) : CoreStarter {
        val calls = mutableListOf<String>()
        val starts = mutableListOf<Pair<String, String?>>()
        val swaps = mutableListOf<ProbeOutbound>()

        override fun start(singbox: String, xray: String?): String? {
            starts += singbox to xray
            calls += "start:" + idIn(singbox + (xray ?: ""))
            return startError
        }

        override fun stop() {
            calls += "stop"
        }

        override fun swap(probe: ProbeOutbound, interrupt: Boolean): String? {
            swaps += probe
            calls += "swap:" + idIn(probe.toString())
            return swapError
        }

        private fun idIn(text: String) = Regex("""srv(\d+)""").find(text)?.groupValues?.get(1) ?: "?"
    }

    private fun server(id: Long, core: CoreKind = CoreKind.SINGBOX) = if (core == CoreKind.XRAY) {
        ServerSpec(
            protocol = "vless", name = "X$id", address = "srv$id", port = 443, core = CoreKind.XRAY,
            uuid = "00000000-0000-0000-0000-00000000000$id",
            transport = Transport(type = "xhttp", path = "/"),
            tls = Tls(security = "reality", sni = "example.com", realityPublicKey = "key", realityShortId = "01"),
        )
    } else {
        ServerSpec(
            protocol = "vless", name = "S$id", address = "srv$id", port = 443, core = CoreKind.SINGBOX,
            uuid = "00000000-0000-0000-0000-00000000000$id",
            tls = Tls(security = "tls", sni = "example.com"),
        )
    }

    private fun input(id: Long, core: CoreKind = CoreKind.SINGBOX, route: RouteSpec = RouteSpec(emptyList())) =
        GenerateInput(server(id, core), route, CoreSettings(), emptyMap(), emptyMap(), "app.phantom.mobile")

    @Test fun swapFailureFallsBackToRestart() = runTest {
        val core = FakeStarter(swapError = "no slot")
        val c = CoreController(core) { input(it) }
        c.start(1); c.switchTo(2, "auto")
        assertEquals(listOf("start:1", "swap:2", "stop", "start:2"), core.calls)
        assertEquals(VpnState.Running(2, null), c.state.value)
    }

    @Test fun startErrorIsReported() = runTest {
        val c = CoreController(FakeStarter(startError = "bad config")) { input(it) }
        assertTrue(c.start(1).isFailure); assertEquals(VpnState.Failed("bad config"), c.state.value)
    }

    @Test fun switchingToXrayServerFromSingboxRestarts() = runTest {
        val core = FakeStarter()
        val c = CoreController(core) { input(it, if (it == 2L) CoreKind.XRAY else CoreKind.SINGBOX) }
        c.start(1)
        assertTrue(c.switchTo(2, "manual").isSuccess)
        assertEquals(listOf("start:1", "stop", "start:2"), core.calls)
        assertEquals(VpnState.Running(2, null), c.state.value)
    }

    @Test fun switchWithinOneCoreSwapsAndKeepsAutoMode() = runTest {
        val core = FakeStarter()
        val c = CoreController(core) { input(it) }
        c.start(1, autoModeId = 7)
        assertTrue(c.switchTo(2, "auto").isSuccess)
        assertEquals(listOf("start:1", "swap:2"), core.calls)
        assertEquals(VpnState.Running(2, 7), c.state.value)
        // The swapped-in outbound is the real one: the core dials its "server".
        assertEquals("srv2", core.swaps.single().outbound["server"]!!.jsonPrimitive.content)
    }

    @Test fun goErrorsAreRedacted() = runTest {
        val c = CoreController(FakeStarter(startError = "dial 00000000-0000-0000-0000-000000000001 failed")) { input(it) }
        c.start(1)
        val failed = c.state.value as VpnState.Failed
        assertFalse(failed.message.contains("00000000-0000"))
    }

    @Test fun wireGuardIsReportedAsFailed() = runTest {
        val core = FakeStarter()
        val c = CoreController(core) {
            input(it).copy(server = ServerSpec(protocol = "wireguard", name = "wg", address = "srv1", port = 51820, core = CoreKind.SINGBOX))
        }
        assertTrue(c.start(1).isFailure)
        assertEquals(VpnState.Failed("WireGuard не поддерживается в этой версии"), c.state.value)
        assertTrue(core.calls.isEmpty())
    }

    @Test fun missingServerIsReportedAsFailed() = runTest {
        val c = CoreController(FakeStarter()) { null }
        assertTrue(c.start(5).isFailure)
        assertTrue(c.state.value is VpnState.Failed)
    }

    @Test fun ruleSetsComeFromTheResolver() = runTest {
        val core = FakeStarter()
        val route = RouteSpec(listOf(RuleSpec(name = "ru", ruleSet = listOf("geoip-ru"), outbound = "direct")))
        var asked: Collection<String>? = null
        val c = CoreController(core, ruleSets = { names -> asked = names; mapOf("geoip-ru" to "/data/rs/geoip-ru.srs") }) {
            input(it, route = route)
        }
        c.start(1)
        assertEquals(listOf("geoip-ru"), asked?.toList())
        val ruleSet = Json.parseToJsonElement(core.starts.single().first).jsonObject["route"]!!.jsonObject["rule_set"]!!.jsonArray
        assertEquals("/data/rs/geoip-ru.srs", ruleSet.single().jsonObject["path"]!!.jsonPrimitive.content)
    }

    @Test fun xrayBridgeGetsAFreshSecretEachStart() = runTest {
        val core = FakeStarter()
        val c = CoreController(core) { input(it, CoreKind.XRAY) }
        c.start(1); c.stop(); c.start(1)
        val secrets = core.starts.map { (singbox, _) ->
            val server = Json.parseToJsonElement(singbox).jsonObject["outbounds"]!!.jsonArray[0].jsonObject
            server["password"]!!.jsonPrimitive.content
        }
        assertEquals(2, secrets.size)
        assertTrue(secrets.all { it.matches(Regex("[0-9a-f]{16}")) })
        assertNotEquals(secrets[0], secrets[1])
    }

    @Test fun restartRegeneratesTheRunningServer() = runTest {
        val core = FakeStarter()
        val c = CoreController(core) { input(it) }
        c.start(3, autoModeId = 1)
        assertTrue(c.restart("settings changed").isSuccess)
        assertEquals(listOf("start:3", "stop", "start:3"), core.calls)
        assertEquals(VpnState.Running(3, 1), c.state.value)
    }

    @Test fun restartWhileStoppedDoesNothing() = runTest {
        val core = FakeStarter()
        val c = CoreController(core) { input(it) }
        assertTrue(c.restart("settings changed").isSuccess)
        assertTrue(core.calls.isEmpty())
        assertEquals(VpnState.Stopped, c.state.value)
    }

    @Test fun switchToMissingServerKeepsTheRunningOne() = runTest {
        val core = FakeStarter()
        val c = CoreController(core) { if (it == 9L) null else input(it) }
        c.start(1, autoModeId = 4)
        assertTrue(c.switchTo(9, "manual").isFailure)
        assertEquals(listOf("start:1"), core.calls)
        assertEquals(VpnState.Running(1, 4), c.state.value)
    }

    @Test fun switchToUnsupportedServerKeepsTheRunningOne() = runTest {
        val core = FakeStarter()
        val c = CoreController(core) {
            if (it == 2L) input(it).copy(server = ServerSpec(protocol = "wireguard", name = "wg", address = "srv2", port = 51820, core = CoreKind.SINGBOX))
            else input(it)
        }
        c.start(1)
        assertTrue(c.switchTo(2, "manual").isFailure)
        assertEquals(listOf("start:1"), core.calls)
        assertEquals(VpnState.Running(1, null), c.state.value)
    }

    @Test fun swappedOutboundResolvesItsServerDirectly() = runTest {
        val core = FakeStarter()
        val c = CoreController(core) { input(it) }
        c.start(1); c.switchTo(2, "auto")
        assertEquals("dns-direct", core.swaps.single().outbound["domain_resolver"]!!.jsonPrimitive.content)
    }

    @Test fun stopReturnsToStopped() = runTest {
        val core = FakeStarter()
        val c = CoreController(core) { input(it) }
        c.start(1); c.stop()
        assertEquals(listOf("start:1", "stop"), core.calls)
        assertEquals(VpnState.Stopped, c.state.value)
    }
}
