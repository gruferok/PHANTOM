package app.phantom.data

import android.content.Context
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.intPreferencesKey
import androidx.datastore.preferences.core.longPreferencesKey
import androidx.datastore.preferences.core.stringPreferencesKey
import androidx.datastore.preferences.preferencesDataStore
import app.phantom.data.model.ManualWatchdogConfig
import java.security.SecureRandom
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.firstOrNull
import kotlinx.coroutines.flow.map

private val Context.settingsDataStore by preferencesDataStore(name = "phantom_settings")

/** What's currently active: a single server, or a saved auto mode running its own selection. */
sealed interface Selection {
    data class Server(val id: Long) : Selection
    data class Auto(val id: Long) : Selection
}

/** App-wide settings that don't belong to any one entity (spec 5.1). */
class SettingsStore(private val context: Context) {
    private val store get() = context.settingsDataStore

    val selection: Flow<Selection?> = store.data.map { prefs ->
        val id = prefs[Keys.SELECTION_ID] ?: return@map null
        when (prefs[Keys.SELECTION_TYPE]) {
            SELECTION_TYPE_SERVER -> Selection.Server(id)
            SELECTION_TYPE_AUTO -> Selection.Auto(id)
            else -> null
        }
    }

    suspend fun setSelection(s: Selection?) {
        store.edit { prefs ->
            when (s) {
                null -> {
                    prefs.remove(Keys.SELECTION_TYPE)
                    prefs.remove(Keys.SELECTION_ID)
                }
                is Selection.Server -> {
                    prefs[Keys.SELECTION_TYPE] = SELECTION_TYPE_SERVER
                    prefs[Keys.SELECTION_ID] = s.id
                }
                is Selection.Auto -> {
                    prefs[Keys.SELECTION_TYPE] = SELECTION_TYPE_AUTO
                    prefs[Keys.SELECTION_ID] = s.id
                }
            }
        }
    }

    val activeRouteId: Flow<Long?> = store.data.map { it[Keys.ACTIVE_ROUTE_ID] }

    suspend fun setActiveRoute(id: Long?) {
        store.edit { prefs ->
            if (id == null) prefs.remove(Keys.ACTIVE_ROUTE_ID) else prefs[Keys.ACTIVE_ROUTE_ID] = id
        }
    }

    val testUrl: Flow<String> = store.data.map { it[Keys.TEST_URL] ?: DEFAULT_TEST_URL }

    suspend fun setTestUrl(url: String) {
        store.edit { it[Keys.TEST_URL] = url }
    }

    val remoteDns: Flow<String> = store.data.map { it[Keys.REMOTE_DNS] ?: DEFAULT_REMOTE_DNS }

    suspend fun setRemoteDns(dns: String) {
        store.edit { it[Keys.REMOTE_DNS] = dns }
    }

    val mtu: Flow<Int> = store.data.map { it[Keys.MTU] ?: DEFAULT_MTU }

    /** Rejects an MTU outside [MTU_RANGE] without writing it; returns whether it was accepted. */
    suspend fun setMtu(mtu: Int): Boolean {
        if (mtu !in MTU_RANGE) return false
        store.edit { it[Keys.MTU] = mtu }
        return true
    }

    val ipv6: Flow<Boolean> = store.data.map { it[Keys.IPV6] ?: false }

    suspend fun setIpv6(enabled: Boolean) {
        store.edit { it[Keys.IPV6] = enabled }
    }

    val manualWatchdog: Flow<ManualWatchdogConfig> = store.data.map { prefs ->
        ManualWatchdogConfig(
            enabled = prefs[Keys.WATCHDOG_ENABLED] ?: false,
            intervalMin = prefs[Keys.WATCHDOG_INTERVAL_MIN] ?: 10,
            checkId = prefs[Keys.WATCHDOG_CHECK_ID],
        )
    }

    suspend fun setManualWatchdog(config: ManualWatchdogConfig) {
        store.edit { prefs ->
            prefs[Keys.WATCHDOG_ENABLED] = config.enabled
            prefs[Keys.WATCHDOG_INTERVAL_MIN] = config.intervalMin
            if (config.checkId == null) prefs.remove(Keys.WATCHDOG_CHECK_ID) else prefs[Keys.WATCHDOG_CHECK_ID] = config.checkId
        }
    }

    /**
     * The reference server of the "без подписки" tab. A subscription keeps its own on
     * [app.phantom.data.entity.SubscriptionEntity.referenceServerId]; that tab has no row to
     * keep it on, and the desktop has the same gap for a group without a subscription row.
     */
    val manualReferenceServerId: Flow<Long?> = store.data.map { it[Keys.MANUAL_REFERENCE_SERVER_ID] }

    suspend fun setManualReferenceServerId(id: Long?) {
        store.edit { prefs ->
            if (id == null) prefs.remove(Keys.MANUAL_REFERENCE_SERVER_ID) else prefs[Keys.MANUAL_REFERENCE_SERVER_ID] = id
        }
    }

    /** The selected order of the servers list, as [app.phantom.checks.ServerSort] spells it. */
    val serverSort: Flow<String> = store.data.map { it[Keys.SERVER_SORT] ?: "" }

    suspend fun setServerSort(sort: String) {
        store.edit { prefs -> prefs[Keys.SERVER_SORT] = sort }
    }

    /** The install's HWID: 16 hex chars from 8 random bytes, generated once and reused after. */
    suspend fun installHwid(): String {
        store.data.map { it[Keys.INSTALL_HWID] }.firstOrNull()?.let { return it }

        val generated = generateHwid()
        var winner = generated
        store.edit { prefs ->
            val current = prefs[Keys.INSTALL_HWID]
            if (current != null) {
                winner = current
            } else {
                prefs[Keys.INSTALL_HWID] = generated
            }
        }
        return winner
    }

    private fun generateHwid(): String {
        val bytes = ByteArray(8)
        SecureRandom().nextBytes(bytes)
        return bytes.joinToString("") { "%02x".format(it) }
    }

    private object Keys {
        val SELECTION_TYPE = stringPreferencesKey("selection_type")
        val SELECTION_ID = longPreferencesKey("selection_id")
        val ACTIVE_ROUTE_ID = longPreferencesKey("active_route_id")
        val TEST_URL = stringPreferencesKey("test_url")
        val REMOTE_DNS = stringPreferencesKey("remote_dns")
        val MTU = intPreferencesKey("mtu")
        val IPV6 = booleanPreferencesKey("ipv6")
        val INSTALL_HWID = stringPreferencesKey("install_hwid")
        val WATCHDOG_ENABLED = booleanPreferencesKey("watchdog_enabled")
        val WATCHDOG_INTERVAL_MIN = intPreferencesKey("watchdog_interval_min")
        val WATCHDOG_CHECK_ID = longPreferencesKey("watchdog_check_id")
        val MANUAL_REFERENCE_SERVER_ID = longPreferencesKey("manual_reference_server_id")
        val SERVER_SORT = stringPreferencesKey("server_sort")
    }

    private companion object {
        const val SELECTION_TYPE_SERVER = "server"
        const val SELECTION_TYPE_AUTO = "auto"
        const val DEFAULT_TEST_URL = "http://cp.cloudflare.com/"
        const val DEFAULT_REMOTE_DNS = "https://8.8.8.8/dns-query"
        const val DEFAULT_MTU = 1500
        val MTU_RANGE = 576..9000
    }
}
