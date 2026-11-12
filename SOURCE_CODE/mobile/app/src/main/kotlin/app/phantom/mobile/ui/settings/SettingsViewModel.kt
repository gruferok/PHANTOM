package app.phantom.mobile.ui.settings

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.data.model.ManualWatchdogConfig
import app.phantom.data.repo.CheckRepo
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.SettingsAccess
import app.phantom.service.CoreController
import app.phantom.service.VpnState
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

private const val RESTART_REASON = "settings changed"

/** `remoteDns` schemes sing-box's DNS transport accepts (spec 5.1: "http(s):// or tls:// / udp"). */
private val REMOTE_DNS_PATTERN = Regex("""^(https?|tls|udp)://\S+$""")

/** Settings screen (spec 5.1 Settings, spec 10 p.8): `remoteDns`/MTU/IPv6 touch the tunnel
 * inbound/DNS, so changing any of them while the VPN is running needs a full
 * [CoreController.restart] — never while stopped, and never for `testUrl` (not part of the
 * generated config) or the watchdog (its own timer, no tunnel involvement).
 *
 * [setMtu]/[setRemoteDns] are commit points, not per-keystroke callbacks: the screen collects a
 * draft locally and calls these only on an explicit "Применить" (or on blur) — every call here
 * writes the setting and, if accepted, restarts a running VPN once. Wiring either one to
 * `onValueChange` would restart the tunnel on every character typed.
 */
class SettingsViewModel(
    private val settings: SettingsAccess,
    private val controller: CoreController,
    private val checks: CheckRepo,
) : ViewModel() {

    // Eagerly, not WhileSubscribed: a setting must read back as its real current value the
    // instant it's asked for (setMtu/setRemoteDns's own accept/reject logic, a test, a future
    // caller that isn't the screen) — WhileSubscribed only starts collecting the moment someone
    // actually collects the flow, so `.value` would silently sit at the seed default until a
    // Compose collector shows up.
    val testUrl: StateFlow<String> = settings.testUrl.stateIn(viewModelScope, SharingStarted.Eagerly, "")
    val remoteDns: StateFlow<String> = settings.remoteDns.stateIn(viewModelScope, SharingStarted.Eagerly, "")
    val mtu: StateFlow<Int> = settings.mtu.stateIn(viewModelScope, SharingStarted.Eagerly, 1500)
    val ipv6: StateFlow<Boolean> = settings.ipv6.stateIn(viewModelScope, SharingStarted.Eagerly, false)
    val manualWatchdog: StateFlow<ManualWatchdogConfig> =
        settings.manualWatchdog.stateIn(viewModelScope, SharingStarted.Eagerly, ManualWatchdogConfig())
    val vpnState: StateFlow<VpnState> = controller.state

    val watchdogChecks: StateFlow<List<ServiceCheckEntity>> =
        checks.observeChecks().stateIn(viewModelScope, SharingStarted.Eagerly, emptyList())

    fun setTestUrl(url: String) {
        viewModelScope.launch { settings.setTestUrl(url) }
    }

    /** Rejects a value outside the accepted range without writing it or restarting anything. */
    fun setMtu(value: Int) {
        viewModelScope.launch {
            if (settings.setMtu(value)) restartIfRunning()
        }
    }

    /** Rejects a value that isn't `http(s)://`/`tls://`/`udp://` + a host, same contract as [setMtu]. */
    fun setRemoteDns(value: String) {
        if (!isValidRemoteDns(value)) return
        viewModelScope.launch {
            settings.setRemoteDns(value)
            restartIfRunning()
        }
    }

    fun setIpv6(enabled: Boolean) {
        viewModelScope.launch {
            settings.setIpv6(enabled)
            restartIfRunning()
        }
    }

    fun setManualWatchdog(config: ManualWatchdogConfig) {
        viewModelScope.launch { settings.setManualWatchdog(config) }
    }

    suspend fun installHwid(): String = settings.installHwid()

    private suspend fun restartIfRunning() {
        if (controller.state.value is VpnState.Running) controller.restart(RESTART_REASON)
    }

    companion object {
        fun isValidRemoteDns(value: String): Boolean = REMOTE_DNS_PATTERN.matches(value.trim())

        fun factory(deps: AppDependencies) = viewModelFactory {
            initializer { SettingsViewModel(deps.settings, deps.runtime.controller, deps.checks) }
        }
    }
}
