package app.phantom.sub.sync

import java.io.ByteArrayInputStream
import java.io.IOException
import java.io.InputStream
import kotlin.random.Random
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class LanSyncProtocolTest {

    // --- codes ---

    @Test fun codeIsSixDigits() {
        val code = LanSyncProtocol.generateCode(Random(7))
        assertEquals(6, code.length)
        assertTrue(code.all { it in '0'..'9' })
    }

    @Test fun sanitizeExtractsDigits() {
        assertEquals("123456", LanSyncProtocol.sanitizeCode("123456"))
        assertEquals("123456", LanSyncProtocol.sanitizeCode(" 123 456 "))
        assertEquals("123456", LanSyncProtocol.sanitizeCode("123-456"))
        // A header-injection attempt becomes digits that cannot match.
        assertEquals("1234", LanSyncProtocol.sanitizeCode("12\r\n34"))
        assertEquals("123456789012", LanSyncProtocol.sanitizeCode("123456789012345"))
        assertEquals("", LanSyncProtocol.sanitizeCode("abc"))
    }

    @Test fun authorization() {
        assertTrue(LanSyncProtocol.isAuthorized("123456", "123456", windowOpen = false))
        assertFalse(LanSyncProtocol.isAuthorized("123456", "123457", windowOpen = false))
        assertFalse(LanSyncProtocol.isAuthorized("123456", "12345", windowOpen = false))
        assertFalse(LanSyncProtocol.isAuthorized("123456", "", windowOpen = false))
        // An open window is the user's explicit, timed consent.
        assertTrue(LanSyncProtocol.isAuthorized("123456", "", windowOpen = true))
        // No code configured is not "no code needed".
        assertFalse(LanSyncProtocol.isAuthorized("", "", windowOpen = false))
        assertFalse(LanSyncProtocol.isAuthorized("", "123456", windowOpen = false))
    }

    // --- requests ---

    @Test fun getRoundTrip() {
        val raw = LanSyncProtocol.buildRequest("GET", "/v1/bundle", "12 34 56", "")
        val request = LanSyncProtocol.parseRequest(raw)
        assertTrue(request.ok)
        assertTrue(request.complete)
        assertEquals("GET", request.method)
        assertEquals("/v1/bundle", request.path)
        assertEquals("123456", request.code)
        assertEquals("", request.body)
    }

    @Test fun postRoundTripWithMultiByteBody() {
        val body = """{"name":"Кофе"}"""
        val raw = LanSyncProtocol.buildRequest("POST", "/v1/bundle", "000000", body)
        // Declared length is bytes, not characters.
        assertTrue(raw.contains("Content-Length: ${body.toByteArray(Charsets.UTF_8).size}"))
        val request = LanSyncProtocol.parseRequest(raw)
        assertTrue(request.ok)
        assertEquals("POST", request.method)
        assertEquals(body, request.body)
    }

    @Test fun byteLevelParsingKeepsMultiByteBodiesIntact() {
        val body = """{"name":"\u041a\u043e\u0444\u0435","n":2}"""
        val raw = LanSyncProtocol.buildRequest("POST", "/v1/bundle", "1", body)
        // Declared length is bytes; the body slice must therefore be taken in bytes too.
        val parsed = LanSyncProtocol.parseRequest(raw.toByteArray(Charsets.UTF_8))
        assertTrue(parsed.ok)
        assertEquals(body, parsed.body)
    }

    @Test fun everyPrefixOfARequestIsIncompleteNotBroken() {
        val raw = LanSyncProtocol.buildRequest("POST", "/v1/bundle", "9", """{"name":"\u041a\u043e\u0444\u0435"}""")
            .toByteArray(Charsets.UTF_8)
        // Cutting anywhere — including inside the Cyrillic body and the header terminator — must
        // give "not yet", never a malformed-message error the server would answer with a 400.
        for (cut in 0 until raw.size) {
            val partial = LanSyncProtocol.parseRequest(raw.copyOfRange(0, cut))
            assertTrue("cut at $cut: ${partial.error}", partial.error.isEmpty())
            assertFalse("cut at $cut", partial.complete)
        }
        assertTrue(LanSyncProtocol.parseRequest(raw).complete)
    }

    @Test fun byteLevelResponseParsingKeepsMultiByteBodiesIntact() {
        val body = """{"name":"\u041a\u043e\u0444\u0435"}"""
        val parsed = LanSyncProtocol.parseResponse(LanSyncProtocol.buildResponse(200, body).toByteArray(Charsets.UTF_8))
        assertTrue(parsed.ok)
        assertEquals(body, parsed.body)
    }

    @Test fun codeAbsentFromRequestWhenEmpty() {
        val raw = LanSyncProtocol.buildRequest("GET", "/v1/hello", "", "")
        assertFalse(raw.contains(LanSync.CODE_HEADER))
        assertEquals("", LanSyncProtocol.parseRequest(raw).code)
    }

    @Test fun partialBodyIsIncomplete() {
        val raw = LanSyncProtocol.buildRequest("POST", "/v1/bundle", "1", """{"a":1}""")
        val cut = raw.dropLast(3)
        val request = LanSyncProtocol.parseRequest(cut)
        assertFalse(request.ok)
        assertFalse(request.complete)
        assertTrue(request.required > cut.toByteArray(Charsets.UTF_8).size)
    }

    @Test fun partialHeadersAreIncomplete() {
        val request = LanSyncProtocol.parseRequest("GET /v1/hello HTTP/1.1\r\nHost: x\r\n")
        assertFalse(request.ok)
        assertTrue(request.error.isEmpty())
    }

    @Test fun malformedRequestsRejected() {
        assertTrue(LanSyncProtocol.parseRequest("NONSENSE\r\n\r\n").error.isNotEmpty())
        assertTrue(LanSyncProtocol.parseRequest("GET / HTTP/1.1\r\nContent-Length: abc\r\n\r\n").error.isNotEmpty())
        assertTrue(LanSyncProtocol.parseRequest("PUT /x HTTP/1.1\r\n\r\n").error.isNotEmpty())
        assertTrue(LanSyncProtocol.parseRequest("GET x HTTP/1.1\r\n\r\n").error.isNotEmpty())
        assertTrue(LanSyncProtocol.parseRequest("GET /x HTTP/2.0\r\n\r\n").error.isNotEmpty())
    }

    @Test fun oversizedDeclaredBodyRejected() {
        val raw = "POST /v1/bundle HTTP/1.1\r\nContent-Length: ${LanSync.MAX_BODY_BYTES + 1}\r\n\r\n"
        assertTrue(LanSyncProtocol.parseRequest(raw).error.isNotEmpty())
    }

    @Test fun headerLookupIgnoresCase() {
        val headers = "GET / HTTP/1.1\r\nX-Phantom-Code: 998877\r\n"
        assertEquals("998877", LanSyncProtocol.headerValue(headers, "x-phantom-code"))
        assertEquals("", LanSyncProtocol.headerValue(headers, "x-absent"))
    }

    // --- reading a message off a socket ---

    @Test fun readMessageInOneGo() {
        val raw = LanSyncProtocol.buildRequest("POST", "/v1/bundle", "1", """{"a":1}""")
        val request = LanSyncProtocol.readMessage(ByteArrayInputStream(raw.toByteArray(Charsets.UTF_8)))
        assertTrue(request.ok)
        assertEquals("""{"a":1}""", request.body)
        assertEquals("1", request.code)
    }

    @Test fun readMessageSurvivesOneByteAtATime() {
        // The worst real case: TCP handing over a byte per read, header terminator included.
        val body = """{"name":"\u041a\u043e\u0444\u0435"}"""
        val raw = LanSyncProtocol.buildRequest("POST", "/v1/bundle", "42", body)
        val request = LanSyncProtocol.readMessage(DribbleInputStream(raw.toByteArray(Charsets.UTF_8)))
        assertTrue(request.ok)
        assertEquals(body, request.body)
        assertEquals("42", request.code)
    }

    @Test fun readMessageReportsAClosedConnection() {
        val raw = LanSyncProtocol.buildRequest("POST", "/v1/bundle", "1", """{"a":"0123456789"}""")
        val bytes = raw.toByteArray(Charsets.UTF_8)
        // Everything but the last few body bytes: the peer hung up mid-message.
        val request = LanSyncProtocol.readMessage(ByteArrayInputStream(bytes.copyOfRange(0, bytes.size - 4)))
        assertFalse(request.ok)
        assertTrue(request.error.isNotEmpty())
    }

    @Test fun readMessageRefusesAnOversizedDeclaredBody() {
        val raw = "POST /v1/bundle HTTP/1.1\r\nContent-Length: ${LanSync.MAX_BODY_BYTES + 1}\r\n\r\n"
        val request = LanSyncProtocol.readMessage(ByteArrayInputStream(raw.toByteArray(Charsets.UTF_8)))
        assertFalse(request.ok)
        assertEquals("body too large", request.error)
    }

    @Test fun readMessageReturnsAGetWithNoBodyAtOnce() {
        val raw = LanSyncProtocol.buildRequest("GET", "/v1/hello", "", "")
        val request = LanSyncProtocol.readMessage(DribbleInputStream(raw.toByteArray(Charsets.UTF_8)))
        assertTrue(request.ok)
        assertEquals("GET", request.method)
        assertEquals("", request.body)
    }

    // --- responses ---

    @Test fun responseRoundTrip() {
        val raw = LanSyncProtocol.buildResponse(200, """{"ok":true}""")
        val response = LanSyncProtocol.parseResponse(raw)
        assertTrue(response.ok)
        assertEquals(200, response.status)
        assertEquals("""{"ok":true}""", response.body)
    }

    @Test fun errorResponsesParse() {
        val response = LanSyncProtocol.parseResponse(LanSyncProtocol.buildResponse(403, """{"error":"forbidden"}"""))
        assertTrue(response.ok)
        assertEquals(403, response.status)
    }

    @Test fun brokenResponsesRejected() {
        assertTrue(LanSyncProtocol.parseResponse("garbage").error.isNotEmpty())
        assertTrue(LanSyncProtocol.parseResponse("HTTP/1.1\r\n\r\n").error.isNotEmpty())
        assertTrue(LanSyncProtocol.parseResponse("HTTP/1.1 abc OK\r\n\r\n").error.isNotEmpty())
        assertTrue(LanSyncProtocol.parseResponse("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nshort").error.isNotEmpty())
    }

    @Test fun statusTextsMatchTheDesktop() {
        assertEquals("OK", LanSyncProtocol.statusText(200))
        assertEquals("Forbidden", LanSyncProtocol.statusText(403))
        assertEquals("Payload Too Large", LanSyncProtocol.statusText(413))
        assertEquals("Internal Server Error", LanSyncProtocol.statusText(500))
    }
}

/** A stream that hands out one byte per read, so the reader's buffering is exercised honestly. */
private class DribbleInputStream(private val data: ByteArray) : InputStream() {
    private var position = 0

    override fun read(): Int = if (position >= data.size) -1 else data[position++].toInt() and 0xFF

    override fun read(b: ByteArray, off: Int, len: Int): Int {
        if (position >= data.size) return -1
        if (len == 0) return 0
        b[off] = data[position++]
        return 1
    }
}
