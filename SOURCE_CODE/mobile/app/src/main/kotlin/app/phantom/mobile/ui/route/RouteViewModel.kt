package app.phantom.mobile.ui.route

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import app.phantom.config.route.AppsMode
import app.phantom.config.route.RouteSpec
import app.phantom.config.route.RuleSpec
import app.phantom.data.dao.RuleSetFileDao
import app.phantom.data.entity.RouteProfileEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.repo.RouteRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.SettingsAccess
import app.phantom.service.CoreController
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

/** What a quick-add rule catches — spec 10 p.5's "домен/суффикс/IP-CIDR/rule-set/приложение/порт". */
enum class QuickRuleKind { DOMAIN, DOMAIN_SUFFIX, IP_CIDR, RULE_SET, PACKAGE, PORT }

enum class RuleSetStatus { DOWNLOADED, NOT_DOWNLOADED, ERROR }

/**
 * Routing profiles list + one profile's editor + the app picker (spec 10 p.5). One class for
 * both, per the task 12 brief's interface: [activate] serves the profile list, the rest serve
 * whichever profile [routeId] names (`0` = a new, unsaved profile). [RouteEditScreen] and
 * [AppPickerScreen] share one instance (scoped to the `route/{id}` back-stack entry) so a change
 * made while picking apps is visible back in the editor without a round trip through the DB.
 *
 * [ensureRuleSets] downloads what a saved profile's `ruleSet` rules reference —
 * `PhantomRuntime.ruleSetManager::ensure` in production (wired once `mobile-t13`'s
 * `RuleSetManager` merged into this branch; see `RouteViewModel.factory`). Status *display*
 * doesn't need it at all — [ruleSetStatus] just reads [RuleSetFileEntity] rows directly.
 */
class RouteViewModel(
    private val routeId: Long,
    private val routes: RouteRepo,
    private val controller: CoreController,
    private val settings: SettingsAccess,
    private val ruleSetFileDao: RuleSetFileDao,
    private val ensureRuleSets: suspend (Collection<String>) -> Map<String, String>,
    servers: ServerRepo? = null,
) : ViewModel() {

    val profiles: StateFlow<List<RouteProfileEntity>> =
        routes.observeAll().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())

    val activeRouteId: StateFlow<Long?> =
        settings.activeRouteId.stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), null)

    /** For the "куда" destination pickers (quick rule form, rule editor): `outbound = "server:<id>"`. */
    val servers: StateFlow<List<ServerEntity>> =
        (servers?.observeAll() ?: kotlinx.coroutines.flow.flowOf(emptyList()))
            .stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())

    data class EditState(
        val id: Long = 0,
        val name: String = "",
        val rules: List<RuleSpec> = emptyList(),
        val final: String = "proxy",
        val appsMode: AppsMode = AppsMode.ALL,
        val apps: List<String> = emptyList(),
        val skipped: List<String> = emptyList(),
    )

    private val _edit = MutableStateFlow(EditState(id = routeId))
    val edit: StateFlow<EditState> = _edit.asStateFlow()

    init {
        if (routeId != 0L) {
            viewModelScope.launch {
                routes.getById(routeId)?.let { e ->
                    _edit.value = EditState(e.id, e.name, e.route.rules, e.route.final, e.route.appsMode, e.route.apps, e.skipped)
                }
            }
        }
    }

    fun setName(name: String) {
        _edit.value = _edit.value.copy(name = name)
    }

    fun setFinal(final: String) {
        _edit.value = _edit.value.copy(final = final)
    }

    fun moveRule(from: Int, to: Int) {
        val list = _edit.value.rules.toMutableList()
        if (from !in list.indices || to !in list.indices || from == to) return
        list.add(to, list.removeAt(from))
        _edit.value = _edit.value.copy(rules = list)
    }

    fun removeRule(index: Int) {
        val list = _edit.value.rules.toMutableList()
        if (index !in list.indices) return
        list.removeAt(index)
        _edit.value = _edit.value.copy(rules = list)
    }

    fun updateRule(index: Int, rule: RuleSpec) {
        val list = _edit.value.rules.toMutableList()
        if (index !in list.indices) return
        list[index] = rule
        _edit.value = _edit.value.copy(rules = list)
    }

    /** New literal rules (domain/IP/app/port) go above the first rule-set (geo) rule: sing-box
     * matches top-down, and a specific override must outrank a broad geo/ruleset match — spec
     * 10 p.5's quick form, task 12 brief's `quickDomainRuleGoesOnTopOfGeoRules`. */
    fun addQuickRule(kind: QuickRuleKind, value: String, outbound: String) {
        if (value.isBlank()) return
        val rule = buildRule(kind, value.trim(), outbound)
        val list = _edit.value.rules.toMutableList()
        val insertAt = list.indexOfFirst { it.ruleSet.isNotEmpty() }.takeIf { it >= 0 } ?: list.size
        list.add(insertAt, rule)
        _edit.value = _edit.value.copy(rules = list)
    }

    fun setApps(mode: AppsMode, packages: List<String>) {
        _edit.value = _edit.value.copy(appsMode = mode, apps = packages)
    }

    fun save() {
        viewModelScope.launch {
            val s = _edit.value
            val route = RouteSpec(rules = s.rules, final = s.final, appsMode = s.appsMode, apps = s.apps)
            val entity = RouteProfileEntity(id = s.id, name = s.name, route = route, skipped = s.skipped)
            val savedId = if (s.id == 0L) routes.insert(entity) else { routes.update(entity); s.id }
            if (s.id == 0L) _edit.value = s.copy(id = savedId)
            ensureRuleSets(s.rules.flatMap { it.ruleSet }.distinct())
        }
    }

    fun delete(id: Long) {
        viewModelScope.launch { routes.delete(id) }
    }

    /** Makes [id] the active profile; restarts the core if it's running (spec 10, service section). */
    fun activate(id: Long) {
        viewModelScope.launch { RouteActivator.activate(settings, controller, id) }
    }

    suspend fun ruleSetStatus(name: String): RuleSetStatus {
        val entry = ruleSetFileDao.getByName(name)
        return when {
            entry?.localPath == null -> RuleSetStatus.NOT_DOWNLOADED
            entry.lastError != null -> RuleSetStatus.ERROR
            else -> RuleSetStatus.DOWNLOADED
        }
    }

    private fun buildRule(kind: QuickRuleKind, value: String, outbound: String): RuleSpec = when (kind) {
        QuickRuleKind.DOMAIN -> RuleSpec(name = value, domain = listOf(value), outbound = outbound)
        QuickRuleKind.DOMAIN_SUFFIX -> RuleSpec(name = value, domainSuffix = listOf(value), outbound = outbound)
        QuickRuleKind.IP_CIDR -> RuleSpec(name = value, ipCidr = listOf(value), outbound = outbound)
        QuickRuleKind.RULE_SET -> RuleSpec(name = value, ruleSet = listOf(value), outbound = outbound)
        QuickRuleKind.PACKAGE -> RuleSpec(name = value, packageName = listOf(value), outbound = outbound)
        QuickRuleKind.PORT -> RuleSpec(name = value, port = listOfNotNull(value.toIntOrNull()), outbound = outbound)
    }

    companion object {
        fun factory(deps: AppDependencies, routeId: Long = 0L) = viewModelFactory {
            initializer {
                RouteViewModel(
                    routeId = routeId,
                    routes = deps.runtime.routes,
                    controller = deps.runtime.controller,
                    settings = deps.settings,
                    ruleSetFileDao = deps.ruleSetFiles,
                    ensureRuleSets = { names -> deps.runtime.ruleSetManager.ensure(names) },
                    servers = deps.runtime.servers,
                )
            }
        }
    }
}
