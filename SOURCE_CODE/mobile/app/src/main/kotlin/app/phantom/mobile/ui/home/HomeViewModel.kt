package app.phantom.mobile.ui.home

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import app.phantom.core.phantomcore.Phantomcore
import app.phantom.data.Selection
import app.phantom.data.entity.RouteProfileEntity
import app.phantom.data.repo.RouteRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.SettingsAccess
import app.phantom.mobile.ui.route.RouteActivator
import app.phantom.service.CoreController
import app.phantom.service.VpnState
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.flatMapLatest
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.flowOf
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.long

/** What the home screen shows (spec 10 p.1): connection state, current server, exit, ping, route. */
class HomeViewModel(
    private val controller: CoreController,
    private val servers: ServerRepo,
    private val routes: RouteRepo,
    private val settings: SettingsAccess,
) : ViewModel() {

    data class UiState(
        val serverName: String? = null,
        val exitCountry: String? = null,
        val latencyMs: Int? = null,
        val routeProfileId: Long? = null,
        val routeProfileName: String? = null,
        val hasSelection: Boolean = false,
        /** False until the first settings/state emission — the UI must not flash "no server" before it knows. */
        val loaded: Boolean = false,
    )

    val state: StateFlow<VpnState> = controller.state

    private val _ui = MutableStateFlow(UiState())
    val ui: StateFlow<UiState> = _ui.asStateFlow()

    /** Bytes/s (up, down), sampled every 2 s while running — same source as the notification.
     * Sampled only while someone collects it (the home screen is on screen): the home screen stays
     * on the back stack for the app's whole life, and a loop in viewModelScope would keep waking
     * the core up every 2 s even with the app in the background. */
    @OptIn(ExperimentalCoroutinesApi::class)
    val traffic: StateFlow<Pair<Long, Long>?> = controller.state
        .map { it is VpnState.Running }
        .distinctUntilChanged()
        .flatMapLatest { running -> if (running) trafficSamples() else flowOf(null) }
        .stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), null)

    val routeProfiles: StateFlow<List<RouteProfileEntity>> =
        routes.observeAll().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())

    init {
        viewModelScope.launch {
            combine(controller.state, settings.selection, settings.activeRouteId) { state, selection, routeId ->
                Triple(state, selection, routeId)
            }.collectLatest { (state, selection, routeId) ->
                val serverId = (state as? VpnState.Running)?.serverId ?: (selection as? Selection.Server)?.id
                val server = serverId?.let { servers.getById(it) }
                val route = routeId?.let { routes.getById(it) }
                _ui.value = UiState(
                    serverName = server?.name,
                    exitCountry = server?.exitCountry,
                    latencyMs = server?.latencyMs?.takeIf { it > 0 },
                    routeProfileId = route?.id,
                    routeProfileName = route?.name,
                    hasSelection = selection != null,
                    loaded = true,
                )
            }
        }
    }

    private fun trafficSamples(): Flow<Pair<Long, Long>?> = flow {
        var last: Pair<Long, Long>? = null
        while (true) {
            val now = withContext(Dispatchers.IO) {
                runCatching {
                    val stats = Json.parseToJsonElement(Phantomcore.queryStats()).jsonObject
                    stats["up"]!!.jsonPrimitive.long to stats["down"]!!.jsonPrimitive.long
                }.getOrNull()
            }
            if (now != null) {
                last?.let { (up, down) ->
                    val seconds = STATS_PERIOD_MS / 1000
                    emit((now.first - up).coerceAtLeast(0) / seconds to (now.second - down).coerceAtLeast(0) / seconds)
                }
                last = now
            }
            delay(STATS_PERIOD_MS)
        }
    }

    fun selectRoute(id: Long) = viewModelScope.launch { RouteActivator.activate(settings, controller, id) }

    companion object {
        private const val STATS_PERIOD_MS = 2000L

        fun factory(deps: AppDependencies) = viewModelFactory {
            initializer { HomeViewModel(deps.runtime.controller, deps.runtime.servers, deps.runtime.routes, deps.settings) }
        }
    }
}
