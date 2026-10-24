package app.phantom.config.gen

import app.phantom.config.IdentityKey
import app.phantom.config.parse.LinkParser
import app.phantom.config.parse.ParseResult
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test

// probeFor() isn't covered by the brief's ConfigGeneratorTest, but it's part of the interface
// ConfigGenerator must produce (used by CoreApi probes/checks/SwapOutbound, spec 6.2/8), so it
// gets its own minimal coverage here.
class ProbeForTest {
    private fun spec(f: String) = (LinkParser.parse(javaClass.getResource("/links/$f")!!.readText().trim()) as ParseResult.Ok).spec

    @Test fun singboxServerCarriesIdentityKeyAndItsRealAddress() {
        val server = spec("vless-reality-vision.txt")
        val probe = ConfigGenerator.probeFor(server)

        assertEquals("probe", probe.outbound["tag"]!!.jsonPrimitive.content)
        assertEquals(IdentityKey.of(server), probe.key)
        assertEquals(server.address, probe.outbound["server"]!!.jsonPrimitive.content)
        assertNull(probe.xray)
    }

    @Test fun xrayServerCarriesIdentityKeyAndItsOwnBridge() {
        val server = spec("vless-xhttp-reality.txt")
        val probe = ConfigGenerator.probeFor(server)

        assertEquals("socks", probe.outbound["type"]!!.jsonPrimitive.content)
        assertEquals("127.0.0.1", probe.outbound["server"]!!.jsonPrimitive.content)
        assertEquals(IdentityKey.of(server), probe.key)
        assertNotNull(probe.xray)
    }
}
