package app.phantom.mobile

import android.content.SharedPreferences
import android.os.Build
import java.util.UUID

/**
 * Who this phone is on the local network: a random id that stays the same across restarts (so a
 * peer recognises the same device rather than listing it twice) and a name the user can change.
 *
 * Kept in its own preferences rather than in `SettingsStore`: the id is not a user setting, it is
 * bookkeeping, and nothing else in the app needs to observe either value.
 */
class LanSyncIdentity(private val prefs: SharedPreferences) {
    /** Generated once and kept forever; a new id would look like a new device to every peer. */
    val id: String
        get() = prefs.getString(KEY_ID, null) ?: UUID.randomUUID().toString().also {
            prefs.edit().putString(KEY_ID, it).apply()
        }

    /** Defaults to something recognisable — "Pixel 7", not "PHANTOM". */
    var name: String
        get() = prefs.getString(KEY_NAME, null) ?: Build.MODEL.orEmpty().ifBlank { "PHANTOM" }
        set(value) {
            prefs.edit().putString(KEY_NAME, value.trim().ifBlank { "PHANTOM" }).apply()
        }

    private companion object {
        const val KEY_ID = "device_id"
        const val KEY_NAME = "device_name"
    }
}
