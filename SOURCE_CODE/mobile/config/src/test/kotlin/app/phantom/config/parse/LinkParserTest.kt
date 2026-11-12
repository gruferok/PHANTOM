package app.phantom.config.parse

import app.phantom.config.model.CoreKind
import org.junit.Assert.*
import org.junit.Test

class LinkParserTest {
    private fun res(name: String) = javaClass.getResource("/links/$name")!!.readText().trim()
    private fun ok(name: String) = (LinkParser.parse(res(name)) as ParseResult.Ok).spec

    @Test fun realityVisionGoesToSingbox() {
        val s = ok("vless-reality-vision.txt")
        assertEquals(CoreKind.SINGBOX, s.core)
        assertEquals("xtls-rprx-vision", s.flow)
        assertEquals("reality", s.tls!!.security)
        assertEquals("0123abcd", s.tls!!.realityShortId)
    }
    @Test fun grpcRealityGoesToSingbox() = assertEquals(CoreKind.SINGBOX, ok("vless-grpc-reality.txt").core)
    @Test fun xhttpGoesToXray() {
        assertEquals(CoreKind.XRAY, ok("vless-xhttp-reality.txt").core)
        assertEquals(CoreKind.XRAY, ok("vless-xhttp-tls.txt").core)
        assertEquals("xhttp", ok("vless-xhttp-tls.txt").transport!!.type)
    }
    @Test fun hysteria2Parsed() {
        val s = ok("hy2.txt")
        assertEquals("hysteria2", s.protocol); assertEquals("salamander", s.hysteria!!.obfsType); assertEquals("Name", s.name)
    }
    @Test fun rawIsNormalisedToTcp() = assertEquals("tcp", ok("vless-reality-vision.txt").transport?.type ?: "tcp")
    @Test fun bodyKeepsGoodAndReportsBad() {
        val all = LinkParser.parseBody(res("body-mixed.txt"))
        assertEquals(5, all.count { it is ParseResult.Ok })
        assertEquals(2, all.count { it is ParseResult.Failed })
    }
    @Test fun unknownSchemeFailsWithReason() {
        val r = LinkParser.parse("foo://x") as ParseResult.Failed
        assertTrue(r.reason.isNotBlank())
    }
    @Test fun hugeNameDoesNotBreakParsing() {
        val long = "x".repeat(4000)
        val s = (LinkParser.parse(res("trojan.txt").substringBefore('#') + "#" + long) as ParseResult.Ok).spec
        assertEquals(4000, s.name.length)
    }

    @Test fun invalidPortsAreRejectedInsteadOfFallingBack() {
        val invalid = listOf("0", "-1", "65536", "not-a-port", "")
        for (port in invalid) {
            val result = LinkParser.parse("vless://user@example.com:$port?type=tcp")
            assertTrue("port '$port' must be rejected", result is ParseResult.Failed)
        }
        assertEquals(
            65535,
            (LinkParser.parse("vless://user@example.com:65535?type=tcp") as ParseResult.Ok).spec.port,
        )
    }

    @Test fun ipv6AuthorityMustBeWellFormed() {
        val valid = LinkParser.parse("vless://user@[2001:db8::1]:443?type=tcp") as ParseResult.Ok
        assertEquals("2001:db8::1", valid.spec.address)
        assertTrue(LinkParser.parse("vless://user@2001:db8::1:443?type=tcp") is ParseResult.Failed)
        assertTrue(LinkParser.parse("vless://user@[2001:db8::1]junk?type=tcp") is ParseResult.Failed)
        assertTrue(LinkParser.parse("vless://user@[example.com]:443?type=tcp") is ParseResult.Failed)
        assertTrue(LinkParser.parse("vless://user@[2001:db8:::1]:443?type=tcp") is ParseResult.Failed)
    }

    @Test fun vmessFragmentIsNotPartOfBase64() {
        val json = """{"id":"uuid","add":"example.com","port":"443","ps":"fragment-safe"}"""
        val encoded = java.util.Base64.getEncoder().encodeToString(json.toByteArray(Charsets.UTF_8))
        val parsed = LinkParser.parse("vmess://$encoded#display-name") as ParseResult.Ok
        assertEquals("fragment-safe", parsed.spec.name)
        assertEquals(443, parsed.spec.port)
    }

    @Test fun vmessRejectsOutOfRangePort() {
        val json = """{"id":"uuid","add":"example.com","port":"70000"}"""
        val encoded = java.util.Base64.getEncoder().encodeToString(json.toByteArray(Charsets.UTF_8))
        assertTrue(LinkParser.parse("vmess://$encoded") is ParseResult.Failed)
    }
}
