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

// A server swapped in later is not in the dns-direct rule for server domains, so every server
// outbound names its resolver itself: dns-remote would go through the proxy it has to reach.
class ServerDomainResolverTest {
    private fun spec(f: String) = (LinkParser.parse(javaClass.getResource("/links/$f")!!.readText().trim()) as ParseResult.Ok).spec

    @Test fun mainAndRuleServersResolveThroughDnsDirect() {
        val route = RouteSpec(rules = listOf(
            RuleSpec(domain = listOf("x.com"), outbound = "server:7"),
            RuleSpec(domain = listOf("y.com"), outbound = "server:8"),
        ))
        val input = GenerateInput(
            spec("vless-reality-vision.txt"), route, CoreSettings(), emptyMap(),
            mapOf(7L to spec("hy2.txt"), 8L to spec("vless-xhttp-tls.txt")), "app.phantom.mobile",
            generation = 3,
        )
        val outbounds = Json.parseToJsonElement(ConfigGenerator.generate(input).singbox).jsonObject["outbounds"]!!.jsonArray.map { it.jsonObject }
        val servers = outbounds.filter { val tag = it["tag"]!!.jsonPrimitive.content; tag.startsWith("server@") || tag.startsWith("rule-") }
        assertEquals(listOf("server@3", "rule-7", "rule-8"), servers.map { it["tag"]!!.jsonPrimitive.content })
        servers.forEach { assertEquals("dns-direct", it["domain_resolver"]!!.jsonPrimitive.content) }
    }
}
