package app.phantom.mobile

import app.phantom.data.Selection
import app.phantom.data.SettingsStore
import app.phantom.data.model.ManualWatchdogConfig
import kotlinx.coroutines.flow.Flow

/**
 * [SettingsStore]'s surface as an interface. `SettingsStore` itself opens a real DataStore off
 * a `Context` on construction, so it can't be built in a plain JVM unit test — every ViewModel
 * that only reads/writes a setting (not the DataStore machinery itself) depends on this instead,
 * so [app.phantom.mobile.ui.servers.ServersViewModelTest] and friends can hand it a fake. Method
 * for method, this mirrors [SettingsStore]; [StoreSettingsAccess] is the real adapter.
 */
interface SettingsAccess {
    val selection: Flow<Selection?>
    val activeRouteId: Flow<Long?>
    val testUrl: Flow<String>
    val remoteDns: Flow<String>
    val mtu: Flow<Int>
    val ipv6: Flow<Boolean>
    val manualWatchdog: Flow<ManualWatchdogConfig>
    val manualReferenceServerId: Flow<Long?>
    val serverSort: Flow<String>

    suspend fun setSelection(selection: Selection?)
    suspend fun setActiveRoute(id: Long?)
    suspend fun setTestUrl(url: String)
    suspend fun setRemoteDns(dns: String)

    /** Rejects an MTU outside range without writing it; returns whether it was accepted. */
    suspend fun setMtu(mtu: Int): Boolean
    suspend fun setIpv6(enabled: Boolean)
    suspend fun setManualWatchdog(config: ManualWatchdogConfig)
    suspend fun setManualReferenceServerId(id: Long?)
    suspend fun setServerSort(sort: String)
    suspend fun installHwid(): String
}

class StoreSettingsAccess(private val store: SettingsStore) : SettingsAccess {
    override val selection: Flow<Selection?> get() = store.selection
    override val activeRouteId: Flow<Long?> get() = store.activeRouteId
    override val testUrl: Flow<String> get() = store.testUrl
    override val remoteDns: Flow<String> get() = store.remoteDns
    override val mtu: Flow<Int> get() = store.mtu
    override val ipv6: Flow<Boolean> get() = store.ipv6
    override val manualWatchdog: Flow<ManualWatchdogConfig> get() = store.manualWatchdog
    override val manualReferenceServerId: Flow<Long?> get() = store.manualReferenceServerId
    override val serverSort: Flow<String> get() = store.serverSort

    override suspend fun setSelection(selection: Selection?) = store.setSelection(selection)
    override suspend fun setActiveRoute(id: Long?) = store.setActiveRoute(id)
    override suspend fun setTestUrl(url: String) = store.setTestUrl(url)
    override suspend fun setRemoteDns(dns: String) = store.setRemoteDns(dns)
    override suspend fun setMtu(mtu: Int): Boolean = store.setMtu(mtu)
    override suspend fun setIpv6(enabled: Boolean) = store.setIpv6(enabled)
    override suspend fun setManualWatchdog(config: ManualWatchdogConfig) = store.setManualWatchdog(config)
    override suspend fun setManualReferenceServerId(id: Long?) = store.setManualReferenceServerId(id)
    override suspend fun setServerSort(sort: String) = store.setServerSort(sort)
    override suspend fun installHwid(): String = store.installHwid()
}
