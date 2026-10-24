package app.phantom.config.gen

import app.phantom.config.parse.LinkParser
import app.phantom.config.parse.ParseResult
import app.phantom.config.route.RouteSpec
import app.phantom.config.route.RuleSpec
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Test

// Review fix round 1: a rule-routed XHTTP server needs its own Xray bridge port too, distinct
// from the main server's, when the main server is also XRAY-core.
class RuleServerBridgeTest {
    private fun spec(f: String) = (LinkParser.parse(javaClass.getResource("/links/$f")!!.readText().trim()) as ParseResult.Ok).spec
    private fun obj(s: String) = Json.parseToJsonElement(s).jsonObject
    private fun outbounds(c: GeneratedConfig) = obj(c.singbox)["outbounds"]!!.jsonArray.map { it.jsonObject }

    @Test fun mainAndRuleXhttpServersGetDistinctBridgePorts() {
        val mainServer = spec("vless-xhttp-reality.txt")
        val ruleServer = spec("vless-xhttp-tls.txt")
        val route = RouteSpec(rules = listOf(RuleSpec(domain = listOf("x.com"), outbound = "server:7")))
        val input = GenerateInput(mainServer, route, CoreSettings(), emptyMap(), mapOf(7L to ruleServer), "app.phantom.mobile")

        val c = ConfigGenerator.generate(input)

        assertEquals(2, c.bridgePortsUsed)

        val socksPorts = outbounds(c)
            .filter { it["type"]?.jsonPrimitive?.content == "socks" }
            .map { it["server_port"]!!.jsonPrimitive.content }
        assertEquals(2, socksPorts.size)
        assertEquals(2, socksPorts.toSet().size)
    }

    @Test fun bridgePortsUsedIsZeroWithoutXray() {
        val mainServer = spec("vless-reality-vision.txt")
        val input = GenerateInput(mainServer, RouteSpec(rules = emptyList()), CoreSettings(), emptyMap(), emptyMap(), "app.phantom.mobile")

        val c = ConfigGenerator.generate(input)

        assertEquals(0, c.bridgePortsUsed)
    }
}
