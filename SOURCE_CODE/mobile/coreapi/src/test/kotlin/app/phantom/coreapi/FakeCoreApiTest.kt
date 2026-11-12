package app.phantom.coreapi

import kotlinx.coroutines.runBlocking
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class FakeCoreApiTest {
    private fun probe(server: String) = ProbeOutbound(JsonObject(mapOf("server" to JsonPrimitive(server))))

    @Test
    fun latencyNullIsFailure() = runBlocking {
        val api = FakeCoreApi()
        api.latency["a.example.com"] = null

        val result = api.urlTest(probe("a.example.com"), "http://cp.cloudflare.com/", 5000)

        assertTrue(result.isFailure)
        assertEquals(1, api.urlCalls)
    }

    @Test
    fun latencyMissingKeyIsFailure() = runBlocking {
        val api = FakeCoreApi()

        val result = api.urlTest(probe("unknown.example.com"), "http://cp.cloudflare.com/", 5000)

        assertTrue(result.isFailure)
    }

    @Test
    fun latencyPresentIsSuccess() = runBlocking {
        val api = FakeCoreApi()
        api.latency["a.example.com"] = 120

        val result = api.urlTest(probe("a.example.com"), "http://cp.cloudflare.com/", 5000)

        assertEquals(120, result.getOrNull())
    }

    @Test
    fun serviceCheckMissingKeyIsUnknownNotFailure() = runBlocking {
        val api = FakeCoreApi()
        val spec = CheckSpec(name = "Google AI Studio (session)", url = "https://aistudio.google.com/")

        val result = api.serviceCheck(probe("a.example.com"), spec)

        assertTrue(result.isSuccess)
        assertEquals(Verdict.UNKNOWN, result.getOrNull()?.verdict)
        assertEquals(spec, api.lastCheck)
        assertEquals(1, api.checkCalls)
    }

    @Test
    fun speedNullIsFailure() = runBlocking {
        val api = FakeCoreApi()
        api.speed["a.example.com"] = null

        val result = api.speedTest(probe("a.example.com"), "https://speed.example.com/", 20000)

        assertFalse(result.isSuccess)
        assertEquals(1, api.speedCalls)
    }

    @Test
    fun swapOutboundRecordsProbe() = runBlocking {
        val api = FakeCoreApi()
        val p = probe("a.example.com")

        val result = api.swapOutbound(p, interrupt = true)

        assertTrue(result.isSuccess)
        assertEquals(listOf(p), api.swaps)
    }
}
