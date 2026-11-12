package app.phantom.sub.sync

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Test

class LanSyncBeaconTest {

    // --- beacons ---

    @Test fun beaconRoundTrip() {
        val beacon = LanSyncBeacon(id = "pc-1", name = "Desk", platform = "pc", port = 45678)
        val peer = LanSyncBeacons.decode(LanSyncBeacons.encode(beacon), "192.168.1.5")!!
        assertEquals("pc-1", peer.id)
        assertEquals("Desk", peer.name)
        assertEquals("pc", peer.platform)
        assertEquals(45678, peer.port)
        // The address comes from the datagram, never from the peer's own claim.
        assertEquals("192.168.1.5", peer.host)
    }

    @Test fun foreignOrBrokenBeaconsIgnored() {
        assertNull(LanSyncBeacons.decode("hello", "10.0.0.1"))
        assertNull(LanSyncBeacons.decode("""{"app":"other","v":1,"id":"x","name":"n","platform":"pc","port":1}""", "10.0.0.1"))
        assertNull(LanSyncBeacons.decode("""{"app":"phantom-lan-sync","v":1,"id":"","name":"n","platform":"pc","port":1}""", "10.0.0.1"))
        assertNull(LanSyncBeacons.decode("""{"app":"phantom-lan-sync","v":1,"id":"x","name":"n","platform":"pc","port":0}""", "10.0.0.1"))
        assertNull(LanSyncBeacons.decode("""{"app":"phantom-lan-sync","v":1,"id":"x","name":"n","platform":"pc","port":70000}""", "10.0.0.1"))
    }

    @Test fun unnamedPeerGetsAPlaceholder() {
        val peer = LanSyncBeacons.decode(
            """{"app":"phantom-lan-sync","v":1,"id":"x","name":"","platform":"android","port":9}""",
            "10.0.0.1",
        )!!
        assertEquals("PHANTOM", peer.name)
    }

    @Test fun beaconCarriesNoCode() {
        val text = LanSyncBeacons.encode(LanSyncBeacon(id = "a", name = "b", platform = "pc", port = 1))
        assertFalse(text.contains("code"))
    }
}
