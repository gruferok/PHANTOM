package app.phantom.config.gen

import app.phantom.config.parse.*
import app.phantom.config.route.*
import kotlinx.serialization.json.*
import org.junit.Assert.*
import org.junit.Test

class ConfigGeneratorTest {
    private fun spec(f: String) = (LinkParser.parse(javaClass.getResource("/links/$f")!!.readText().trim()) as ParseResult.Ok).spec
    private val ruDirect = RouteSpec(rules = listOf(
        RuleSpec(name = "dns", action = "hijack-dns", protocol = listOf("dns")),
        RuleSpec(name = "ru", ruleSet = listOf("geoip-ru"), outbound = "direct")), final = "proxy")
    private fun gen(server: String, route: RouteSpec = ruDirect, files: Map<String, String> = mapOf("geoip-ru" to "/data/rs/geoip-ru.srs")) =
        ConfigGenerator.generate(GenerateInput(spec(server), route, CoreSettings(), files, emptyMap(), "app.phantom.mobile"))
    private fun obj(s: String) = Json.parseToJsonElement(s).jsonObject
    private fun outbounds(c: GeneratedConfig) = obj(c.singbox)["outbounds"]!!.jsonArray.map { it.jsonObject }

    @Test fun proxyIsASlotPointingAtTheServer() {
        val slot = outbounds(gen("vless-reality-vision.txt")).first { it["tag"]!!.jsonPrimitive.content == "proxy" }
        assertEquals("phantom-slot", slot["type"]!!.jsonPrimitive.content)
        assertEquals("server@1", slot["target"]!!.jsonPrimitive.content)
    }
    @Test fun singboxServerHasNoXray() = assertNull(gen("vless-reality-vision.txt").xray)
    @Test fun xhttpServerIsBridgedThroughXray() {
        val c = gen("vless-xhttp-reality.txt")
        assertNotNull(c.xray)
        val server = outbounds(c).first { it["tag"]!!.jsonPrimitive.content == "server@1" }
        assertEquals("socks", server["type"]!!.jsonPrimitive.content)
        val inb = obj(c.xray!!)["inbounds"]!!.jsonArray[0].jsonObject
        assertEquals("127.0.0.1", inb["listen"]!!.jsonPrimitive.content)
    }
    @Test fun ownPackageAlwaysExcluded() {
        val tun = obj(gen("hy2.txt").singbox)["inbounds"]!!.jsonArray.first { it.jsonObject["type"]!!.jsonPrimitive.content == "tun" }.jsonObject
        assertTrue(tun["exclude_package"]!!.jsonArray.any { it.jsonPrimitive.content == "app.phantom.mobile" })
    }
    @Test fun onlyModeUsesIncludePackage() {
        val c = gen("hy2.txt", ruDirect.copy(appsMode = AppsMode.ONLY, apps = listOf("org.telegram.messenger")))
        val tun = obj(c.singbox)["inbounds"]!!.jsonArray.first { it.jsonObject["type"]!!.jsonPrimitive.content == "tun" }.jsonObject
        assertEquals(listOf("org.telegram.messenger"), tun["include_package"]!!.jsonArray.map { it.jsonPrimitive.content })
    }
    @Test fun onlyModeDoesNotAlsoWriteADenyList() {
        val c = gen("hy2.txt", ruDirect.copy(appsMode = AppsMode.ONLY, apps = listOf("org.telegram.messenger")))
        val tun = obj(c.singbox)["inbounds"]!!.jsonArray.first { it.jsonObject["type"]!!.jsonPrimitive.content == "tun" }.jsonObject
        // Android accepts an allow list or a deny list, never both; emitting both left the
        // capture to whichever side read the config first.
        assertNull(tun["exclude_package"])
        assertEquals(listOf("org.telegram.messenger"), tun["include_package"]!!.jsonArray.map { it.jsonPrimitive.content })
    }

    @Test fun onlyModeWithNoAppsCapturesEverythingButOurselves() {
        val c = gen("hy2.txt", ruDirect.copy(appsMode = AppsMode.ONLY, apps = emptyList()))
        val tun = obj(c.singbox)["inbounds"]!!.jsonArray.first { it.jsonObject["type"]!!.jsonPrimitive.content == "tun" }.jsonObject
        assertNull(tun["include_package"])
        assertEquals(listOf("app.phantom.mobile"), tun["exclude_package"]!!.jsonArray.map { it.jsonPrimitive.content })
    }

    @Test fun exceptModeKeepsTheDenyList() {
        val c = gen("hy2.txt", ruDirect.copy(appsMode = AppsMode.EXCEPT, apps = listOf("com.android.chrome")))
        val tun = obj(c.singbox)["inbounds"]!!.jsonArray.first { it.jsonObject["type"]!!.jsonPrimitive.content == "tun" }.jsonObject
        assertNull(tun["include_package"])
        assertEquals(
            listOf("app.phantom.mobile", "com.android.chrome"),
            tun["exclude_package"]!!.jsonArray.map { it.jsonPrimitive.content },
        )
    }

    @Test fun chainProbeCarriesTheReferenceAsADetour() {
        val measured = spec("vless-reality-vision.txt")
        val reference = spec("hy2.txt")
        val probe = ConfigGenerator.probeForChain(measured, reference)
        assertEquals("probe", probe.outbound["tag"]!!.jsonPrimitive.content)
        assertEquals("probe-reference", probe.detour!!["tag"]!!.jsonPrimitive.content)
        assertNull(probe.xray)
    }

    @Test fun chainProbeRefusesAnXrayLegInsteadOfMeasuringWrong() {
        // An Xray probe outbound is a local socks inbound: a detour would route 127.0.0.1
        // through the reference instead of the server.
        val xray = spec("vless-xhttp-reality.txt")
        assertThrows(UnsupportedServerException::class.java) {
            ConfigGenerator.probeForChain(xray, spec("hy2.txt"))
        }
    }

    @Test fun ruleSetIsLocalBinary() {
        val rs = obj(gen("hy2.txt").singbox)["route"]!!.jsonObject["rule_set"]!!.jsonArray[0].jsonObject
        assertEquals("local", rs["type"]!!.jsonPrimitive.content); assertEquals("binary", rs["format"]!!.jsonPrimitive.content)
    }
    @Test fun missingRuleSetSkipsRuleWithWarning() {
        val c = gen("hy2.txt", files = emptyMap())
        val rules = obj(c.singbox)["route"]!!.jsonObject["rules"]!!.jsonArray
        assertTrue(rules.none { it.jsonObject["rule_set"] != null })
        assertTrue(c.warnings.any { "geoip-ru" in it })
    }
    @Test fun ruleToMissingServerIsSkippedNotRedirected() {
        val c = gen("hy2.txt", RouteSpec(rules = listOf(RuleSpec(domain = listOf("x.com"), outbound = "server:42"))))
        val rules = obj(c.singbox)["route"]!!.jsonObject["rules"]!!.jsonArray
        assertTrue(rules.none { "x.com" in it.toString() })
        assertTrue(c.warnings.any { "42" in it })
    }
    @Test fun serverDomainsResolveDirect() {
        val dnsRules = obj(gen("vless-reality-vision.txt").singbox)["dns"]!!.jsonObject["rules"]!!.jsonArray.toString()
        assertTrue("a.example.com" in dnsRules)
    }
    @Test fun goldenFilesMatch() {
        for (f in listOf("vless-reality-vision", "vless-grpc-reality", "vless-xhttp-reality", "vless-xhttp-tls", "hy2")) {
            val c = gen("$f.txt")
            val golden = javaClass.getResource("/golden/$f.json")?.readText()
            if (golden == null) error("golden/$f.json missing: write it from this output after review:\n${c.singbox}")
            assertEquals(obj(golden), obj(c.singbox))
        }
    }
}
