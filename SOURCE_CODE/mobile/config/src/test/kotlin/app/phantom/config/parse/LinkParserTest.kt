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
}
