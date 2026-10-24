package app.phantom.mobile.ui.auto

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import app.phantom.auto.AutoRuntime
import app.phantom.auto.AutoState
import app.phantom.coreapi.auto.AutoModeConfig
import app.phantom.data.entity.AutoModeEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.data.repo.AutoModeRepo
import app.phantom.data.repo.CheckRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.data.repo.SubscriptionRepo
import app.phantom.mobile.AppDependencies
import app.phantom.service.CoreController
import app.phantom.service.VpnState
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

/**
 * Auto modes list + one mode's editor + its live status (spec 6, spec 10 p.6). One class for
 * all three, the same shape task 12's `RouteViewModel` already established for its own list +
 * editor + app picker.
 *
 * The live [AutoRuntime] for a *running* mode isn't a repo — it's a single mutable field the
 * service sets ([app.phantom.service.PhantomRuntime.auto]), non-null only while that exact mode
 * drives the VPN. [currentAutoRuntime] reads it fresh every time [controller]'s state confirms
 * this mode is the one running, rather than caching a possibly-stale reference.
 */
class AutoViewModel(
    private val autoModeId: Long,
    private val autoModes: AutoModeRepo,
    private val subscriptions: SubscriptionRepo,
    private val checksRepo: CheckRepo,
    private val servers: ServerRepo,
    private val controller: CoreController,
    private val currentAutoRuntime: () -> AutoRuntime?,
) : ViewModel() {

    val modes: StateFlow<List<AutoModeEntity>> =
        autoModes.observeAll().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())
    val subscriptionsList: StateFlow<List<SubscriptionEntity>> =
        subscriptions.observeAll().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())
    val checksList: StateFlow<List<ServiceCheckEntity>> =
        checksRepo.observeChecks().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())
    val serversList: StateFlow<List<ServerEntity>> =
        servers.observeAll().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())
    val vpnState: StateFlow<VpnState> = controller.state

    data class EditState(val id: Long = 0, val config: AutoModeConfig = AutoModeConfig(name = ""))

    private val _edit = MutableStateFlow(EditState(id = autoModeId))
    val edit: StateFlow<EditState> = _edit.asStateFlow()

    private val _autoState = MutableStateFlow<AutoState?>(null)
    val autoState: StateFlow<AutoState?> = _autoState.asStateFlow()

    init {
        if (autoModeId != 0L) {
            viewModelScope.launch {
                autoModes.getById(autoModeId)?.let { _edit.value = EditState(it.id, it.mode) }
            }
        }
        // Follows whichever AutoRuntime is actually running this mode, dropping to null the
        // instant the VPN stops, switches to a different mode, or goes manual.
        viewModelScope.launch {
            controller.state.collectLatest { state ->
                val running = state is VpnState.Running && state.autoModeId == autoModeId
                val auto = if (running) currentAutoRuntime() else null
                if (auto != null) {
                    auto.state.collectLatest { _autoState.value = it }
                } else {
                    _autoState.value = null
                }
            }
        }
    }

    fun setConfig(config: AutoModeConfig) {
        _edit.value = _edit.value.copy(config = config)
    }

    /** Non-null only for a syntactically invalid regex — spec 10 p.6 "regex имени с проверкой синтаксиса". */
    fun nameRegexError(pattern: String): String? {
        if (pattern.isEmpty()) return null
        return runCatching { Regex(pattern) }.exceptionOrNull()?.message
    }

    fun save(onSaved: (Long) -> Unit) {
        viewModelScope.launch {
            val s = _edit.value
            val id = if (s.id == 0L) {
                autoModes.insert(AutoModeEntity(mode = s.config))
            } else {
                autoModes.update(AutoModeEntity(id = s.id, mode = s.config))
                s.id
            }
            onSaved(id)
        }
    }

    fun delete(id: Long) {
        viewModelScope.launch { autoModes.delete(id) }
    }

    /** "Пересобрать сейчас" (spec 10 p.6) — only meaningful while this mode is actually running. */
    fun reselectNow() {
        viewModelScope.launch { currentAutoRuntime()?.reselectNow("manual") }
    }

    suspend fun exportText(id: Long): String? =
        autoModes.getById(id)?.mode?.toPortable(subscriptions, checksRepo)?.encode()

    /** [onError] surfaces a parse failure to the UI (review finding) instead of the button
     * silently doing nothing on a bad paste — the reason string comes straight from the
     * `kotlinx.serialization` exception, same "show the terse diagnostic, don't invent a friendlier
     * one" precedent [app.phantom.sub.link.LinkImport.Unknown.reason] already set for a bundle/link
     * that doesn't parse. */
    fun importFromText(text: String, onImported: (Long) -> Unit, onError: (String) -> Unit = {}) {
        viewModelScope.launch {
            val result = decodePortableAutoModeResult(text)
            val portable = result.getOrNull()
            if (portable == null) {
                onError(result.exceptionOrNull()?.message ?: "invalid auto mode text")
                return@launch
            }
            val config = portable.toConfig(subscriptions, checksRepo)
            val id = autoModes.insert(AutoModeEntity(mode = config))
            onImported(id)
        }
    }

    companion object {
        fun factory(deps: AppDependencies, autoModeId: Long = 0L) = viewModelFactory {
            initializer {
                AutoViewModel(
                    autoModeId = autoModeId,
                    autoModes = deps.runtime.autoModes,
                    subscriptions = deps.subscriptions,
                    checksRepo = deps.checks,
                    servers = deps.runtime.servers,
                    controller = deps.runtime.controller,
                    currentAutoRuntime = { deps.runtime.auto },
                )
            }
        }
    }
}
