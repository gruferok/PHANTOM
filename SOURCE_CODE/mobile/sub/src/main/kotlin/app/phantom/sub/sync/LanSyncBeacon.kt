package app.phantom.sub.sync

import kotlinx.serialization.Serializable
import kotlinx.serialization.SerializationException
import kotlinx.serialization.json.Json

/**
 * The discovery beacon: what a device says about itself every couple of seconds while the sync
 * dialog is open, and what [LanSyncPeer] is built from. Kept apart from [LanSyncProtocol] only
 * because it is the one part of the wire format that needs `kotlinx.serialization`; the field
 * names are the contract and match the desktop's `LanSyncService`.
 */
@Serializable
data class LanSyncBeacon(
    val app: String = LanSync.APP_TAG,
    val v: Int = LanSync.PROTOCOL_VERSION,
    val id: String,
    val name: String,
    val platform: String,
    val port: Int,
)

/** A device to sync with: what discovery found, or what the user typed in by address. */
data class LanSyncPeer(
    val id: String,
    val name: String,
    /** "pc", "android", or "manual" for an address entered by hand. */
    val platform: String,
    val host: String,
    val port: Int,
    val version: Int = LanSync.PROTOCOL_VERSION,
)

object LanSyncBeacons {
    private val json = Json { ignoreUnknownKeys = true }

    fun encode(beacon: LanSyncBeacon): String = json.encodeToString(LanSyncBeacon.serializer(), beacon)

    /**
     * A beacon from the wire, or null when it is not ours. `host` is the address the datagram
     * arrived from: a peer's own claim about where it is is worth nothing, and the datagram
     * already said it.
     */
    fun decode(text: String, host: String): LanSyncPeer? {
        val beacon = try {
            json.decodeFromString(LanSyncBeacon.serializer(), text)
        } catch (e: SerializationException) {
            return null
        } catch (e: IllegalArgumentException) {
            return null
        }
        if (beacon.app != LanSync.APP_TAG) return null
        if (beacon.id.isEmpty()) return null
        if (beacon.port <= 0 || beacon.port > 65535) return null
        return LanSyncPeer(
            id = beacon.id,
            name = beacon.name.ifEmpty { "PHANTOM" },
            platform = beacon.platform,
            host = host,
            port = beacon.port,
            version = beacon.v,
        )
    }
}
