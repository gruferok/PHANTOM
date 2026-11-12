package app.phantom.mobile.ui.servers

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import app.phantom.checks.CheckRunner
import app.phantom.checks.CheckTarget
import app.phantom.checks.MarkerStages
import app.phantom.checks.ServerMarker
import app.phantom.checks.ServerSort
import app.phantom.checks.ServerSorting
import app.phantom.checks.SortableServer
import app.phantom.config.gen.ConfigGenerator
import app.phantom.coreapi.CheckSpec
import app.phantom.coreapi.CoreApi
import app.phantom.coreapi.Verdict
import app.phantom.data.Selection
import app.phantom.data.entity.CheckResultEntity
import app.phantom.data.entity.ServerCheckStatsEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.data.repo.CheckRepo
import app.phantom.data.repo.MarkerRepo
import app.phantom.data.repo.ServerCheckStatsRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.data.repo.SubscriptionRepo
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.SettingsAccess
import app.phantom.service.CoreController
import app.phantom.service.VpnState
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit

/**
 * Состояние фильтров серверов: пользователь включает/выключает чипсы, и список фильтруется
 * по всем включённым критериям одновременно (И-логика).
 *
 * [showOnlyDirectPingPassed] — только серверы с успешным прямым пингом (маркер direct_ping, passed=true).
 * [showOnlyChainPingPassed] — только с успешным пингом через эталон (chain_ping).
 * [showOnlyStudioAccess] — только с доступом к студии (маркер studio_access).
 * [minSpeedBps] — только с скоростью_download_ >= заданного порога (в б/с).
 * [showOnlyBlacklisted] — только серверы в ЧС (для перепроверки).
 * [minFailCount] — только с числом неудач подряд >= заданного.
 */
data class ServerFilter(
    val showOnlyDirectPingPassed: Boolean = false,
    val showOnlyChainPingPassed: Boolean = false,
    val showOnlyStudioAccess: Boolean = false,
    val minSpeedBps: Long? = null,
    val showOnlyBlacklisted: Boolean = false,
    val minFailCount: Int? = null,
)

/**
 * Servers list + actions (spec 10 p.2): tabs by subscription, ping all, select, run a check,
 * speed test, all bounded to at most [MAX_CONCURRENT] calls in flight through the core.
 *
 * Testing is **non-destructive** here, exactly as in the desktop pipeline: a stage that fails an
 * address writes a marker for it ([MarkerStages]) and nothing else. The address stays in its
 * subscription, and [serversFor] orders the list by whichever marker the user picked — including
 * the throughput reached *through* the group's reference server, which is its own sort entry.
 */
class ServersViewModel(
    private val servers: ServerRepo,
    private val subscriptions: SubscriptionRepo,
    private val checks: CheckRepo,
    private val coreApi: CoreApi,
    private val settings: SettingsAccess,
    private val controller: CoreController,
    private val checkRunner: CheckRunner,
    private val markers: MarkerRepo,
    private val serverCheckStats: ServerCheckStatsRepo,
    private val clock: () -> Long = { System.currentTimeMillis() },
) : ViewModel() {

    val subscriptionsList = subscriptions.observeAll().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList<SubscriptionEntity>())
    val checksList = checks.observeChecks().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList<ServiceCheckEntity>())

    /** The manually selected server, so the list can mark it; null for none or an auto mode. */
    val selectedServerId = settings.selection.map { (it as? Selection.Server)?.id }
        .stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), null)

    /** The order the list is drawn in. Persisted, so a reopened screen keeps the chosen sort. */
    private val _sort = MutableStateFlow<ServerSort>(ServerSort.Manual)
    val sort: StateFlow<ServerSort> = _sort.asStateFlow()

    /** Set as soon as the user picks an order, so the stored one cannot overwrite the choice on
     * a slow first read. */
    private var sortChosen = false

    /** Активные фильтры списка серверов. Пользователь включает/выключает чипсы на экране. */
    private val _serverFilter = MutableStateFlow(ServerFilter())
    val serverFilter: StateFlow<ServerFilter> = _serverFilter.asStateFlow()

    /** Серверы в ЧС, для отдельного экрана/секции «перепроверить». */
    val blacklistedServers = serverCheckStats.observeBlacklisted()
        .stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())

    init {
        viewModelScope.launch {
            val saved = ServerSorting.parse(settings.serverSort.first())
            if (!sortChosen) _sort.value = saved
        }
    }

    fun setSort(sort: ServerSort) {
        sortChosen = true
        _sort.value = sort
        viewModelScope.launch { settings.setServerSort(ServerSorting.spell(sort)) }
    }

    /** Установить/снять один чипс фильтра. Вызывается из UI при тапе на чипс. */
    fun setFilter(update: (ServerFilter) -> ServerFilter) {
        _serverFilter.value = update(_serverFilter.value)
    }

    /** Снять все фильтры (показать все серверы текущей вкладки). */
    fun clearFilters() {
        _serverFilter.value = ServerFilter()
    }

    /** `null` means the "без подписки" tab: hand-added or rule-produced servers (spec 5.1 `Server`). */
    fun serversFor(subscriptionId: Long?): Flow<List<ServerEntity>> = combine(
        baseServers(subscriptionId),
        markers.observeAll(),
        serverCheckStats.observeAll().map { list ->
            list.associate { it.serverId to it }
        },
        _sort,
        _serverFilter,
    ) { list, markersByServer, statsByServer, sort, filter ->
        // 1. Filters (AND logic: every enabled criterion must pass).
        val filtered = list.filter { server ->
            val stats = statsByServer[server.id]
            if (filter.showOnlyDirectPingPassed) {
                val m = markersByServer[server.id]?.get(MarkerStages.DIRECT_PING)
                if (m == null || !m.passed) return@filter false
            }
            if (filter.showOnlyChainPingPassed) {
                val m = markersByServer[server.id]?.get(MarkerStages.CHAIN_PING)
                if (m == null || !m.passed) return@filter false
            }
            if (filter.showOnlyStudioAccess) {
                val m = markersByServer[server.id]?.get("studio_access")
                if (m == null || !m.passed) return@filter false
            }
            filter.minSpeedBps?.let { threshold ->
                val speed = if (server.dlBps > 0) server.dlBps else server.ulBps
                if (speed < threshold) return@filter false
            }
            if (filter.showOnlyBlacklisted) {
                if (stats == null || !stats.isBlacklisted) return@filter false
            }
            filter.minFailCount?.let { threshold ->
                if (stats == null || stats.failCount < threshold) return@filter false
            }
            true
        }

        // 2. Sort on the filtered set.
        val byId = filtered.associateBy { it.id }
        ServerSorting.sort(
            filtered.map { server ->
                val stats = statsByServer[server.id]
                it.toSortable(
                    markersByServer[it.id].orEmpty(),
                    failCount = stats?.failCount ?: 0,
                    lastCheckAt = stats?.lastCheckAt ?: 0,
                )
            },
            sort,
        )
            .mapNotNull { byId[it.id] }
    }

    private fun baseServers(subscriptionId: Long?): Flow<List<ServerEntity>> =
        if (subscriptionId != null) {
            servers.observeForSubscription(subscriptionId)
        } else {
            servers.observeAll().map { list -> list.filter { it.subscriptionId == null } }
        }

    fun resultsFor(serverId: Long): Flow<List<CheckResultEntity>> = checks.observeResultsForServer(serverId)

    /** Which tests this address passes, for the row's badges. */
    fun markersFor(serverId: Long): Flow<Map<String, ServerMarker>> = markers.observeForServer(serverId)

    /** Every marker of every address: the sort sheet offers only the stages that exist. */
    fun markerIndex(): Flow<Map<Long, Map<String, ServerMarker>>> = markers.observeAll()

    /** Every server of every tab, for the reference picker: the yardstick may come from any group. */
    fun allServers(): Flow<List<ServerEntity>> = servers.observeAll()

    /**
     * The reference of one tab; `null` for a tab that never chose one.
     *
     * Reads [subscriptions] directly instead of the [subscriptionsList] state holder: that one
     * starts as an empty list and only fills once something is collecting it (the screen may not
     * be on screen when a plan runs), and a one-shot read of a `WhileSubscribed` state would
     * then answer "this tab has no reference" — silently skipping every chained stage.
     */
    fun referenceServer(subscriptionId: Long?): Flow<ServerEntity?> =
        if (subscriptionId != null) {
            subscriptions.observeAll()
                .map { subs -> subs.firstOrNull { it.id == subscriptionId }?.referenceServerId }
                .map { id -> id?.let { servers.getById(it) } }
        } else {
            settings.manualReferenceServerId.map { id -> id?.let { servers.getById(it) } }
        }

    fun setReference(subscriptionId: Long?, serverId: Long?) {
        viewModelScope.launch {
            if (subscriptionId == null) {
                settings.setManualReferenceServerId(serverId)
                return@launch
            }
            val subscription = subscriptions.getById(subscriptionId) ?: return@launch
            subscriptions.update(subscription.copy(referenceServerId = serverId))
        }
    }

    /** The servers of one tab, as [serversFor] shows them: `null` is the "без подписки" tab. */
    private suspend fun groupOf(subscriptionId: Long?): List<ServerEntity> =
        if (subscriptionId != null) servers.getForSubscription(subscriptionId) else baseServers(null).first()

    /** Fire-and-forget: pings every server of the tab ([subscriptionId], `null` = "без подписки"),
     * writing `latencyMs`/`latencyAt` (spec 6.2: upped, -1 on failure) and a [MarkerStages.DIRECT_PING]
     * marker, at most [MAX_CONCURRENT] in flight at once. */
    fun pingAll(subscriptionId: Long?) {
        viewModelScope.launch {
            val list = groupOf(subscriptionId)
            val testUrl = settings.testUrl.first()
            val semaphore = Semaphore(MAX_CONCURRENT)
            coroutineScope {
                list.map { server ->
                    async {
                        semaphore.withPermit { pingOne(server, testUrl) }
                    }
                }.awaitAll()
            }
        }
    }

    /** Per-row "пинг" (context menu), as opposed to the subscription-wide [pingAll]. */
    fun pingOne(serverId: Long) {
        viewModelScope.launch {
            val server = servers.getById(serverId) ?: return@launch
            pingOne(server, settings.testUrl.first())
        }
    }

    private suspend fun pingOne(server: ServerEntity, testUrl: String) {
        val probe = runCatching { ConfigGenerator.probeFor(server.spec) }.getOrNull()
        if (probe == null) {
            // Never measured, so no marker: "not measured" and "failed" are different verdicts.
            return
        }
        val latency = coreApi.urlTest(probe, testUrl, PING_TIMEOUT_MS).getOrNull()
        // Re-read: a speed test of the same group may have written this row meanwhile.
        val current = servers.getById(server.id) ?: return
        servers.update(current.copy(latencyMs = latency ?: FAILED_LATENCY, latencyAt = clock()))
        val passed = latency != null && latency > 0
        mark(server.id, MarkerStages.DIRECT_PING, passed, if (passed) "" else "нет ответа на пинг", latency?.toLong() ?: -1)
        serverCheckStats.recordCheck(server.id, passed, clock())
    }

    /** Sets the manual selection; hot-swaps the outbound if the VPN is already running (spec 10, service section). */
    fun select(serverId: Long) {
        viewModelScope.launch {
            settings.setSelection(Selection.Server(serverId))
            if (controller.state.value is VpnState.Running) controller.switchTo(serverId, "manual selection")
        }
    }

    /** Runs one check against one server (context menu "проверить"), recording the outcome. */
    fun runCheck(serverId: Long, checkId: Long) {
        viewModelScope.launch {
            val server = servers.getById(serverId) ?: return@launch
            val check = checks.getCheck(checkId) ?: return@launch
            runCheckOn(server, check)
        }
    }

    /** Runs one check against every server of the tab ("проверить все"), bounded like [pingAll]. */
    fun runAllChecks(subscriptionId: Long?, checkId: Long) {
        viewModelScope.launch {
            val check = checks.getCheck(checkId) ?: return@launch
            val list = groupOf(subscriptionId)
            val semaphore = Semaphore(MAX_CONCURRENT)
            coroutineScope {
                list.map { server -> async { semaphore.withPermit { runCheckOn(server, check) } } }.awaitAll()
            }
        }
    }

    private suspend fun runCheckOn(server: ServerEntity, check: ServiceCheckEntity) {
        val probe = runCatching { ConfigGenerator.probeFor(server.spec) }.getOrNull() ?: return
        val outcome = checkRunner.run(check.toSpec(), check.authSapisid, check.authOrigin, CheckTarget(server.identityKey, probe))
        checks.recordResult(
            CheckResultEntity(
                serverId = server.id,
                checkId = check.id,
                verdict = outcome.verdict.wire,
                matchedRule = outcome.matchedRule,
                status = outcome.status,
                at = clock(),
            ),
        )
        markCheck(server.id, check, outcome.verdict, outcome.matchedRule, "HTTP ${outcome.status}")
        serverCheckStats.recordCheck(server.id, outcome.verdict == Verdict.OK, clock())
    }

    fun runSpeed(serverId: Long) {
        viewModelScope.launch {
            val server = servers.getById(serverId) ?: return@launch
            measureSpeed(server, settings.testUrl.first())
        }
    }

    /** Speed of every server of the tab, one at a time (spec 6.2: parallel runs would share the
     * link and measure each other), in the order the list shows them. Servers that answered no
     * ping go last: a speed test on them only waits out its timeout. */
    fun speedAll(subscriptionId: Long?) {
        viewModelScope.launch {
            val testUrl = settings.testUrl.first()
            for (server in groupOf(subscriptionId).sortedBy { it.latencyMs == FAILED_LATENCY }) {
                measureSpeed(server, testUrl)
            }
        }
    }

    private suspend fun measureSpeed(server: ServerEntity, testUrl: String) {
        val probe = runCatching { ConfigGenerator.probeFor(server.spec) }.getOrNull() ?: return
        val result = coreApi.speedTest(probe, testUrl, SPEED_TIMEOUT_MS).getOrNull()
        // Re-read: a ping or check may have written this row while the test ran.
        val current = servers.getById(server.id) ?: return
        servers.update(current.copy(dlBps = result?.dlBps ?: 0, ulBps = result?.ulBps ?: 0, speedAt = clock()))
        val passed = result != null && (result.dlBps > 0 || result.ulBps > 0)
        mark(
            server.id, MarkerStages.SPEED, passed,
            if (passed) "" else "скорость не измерена",
            dlBps = result?.dlBps ?: -1, ulBps = result?.ulBps ?: -1,
        )
        serverCheckStats.recordCheck(server.id, passed, clock())
    }

    /**
     * The whole plan for one tab, in the order the desktop pipeline runs it: the reference proves
     * itself first, then a direct ping, then the same probe through the reference, then every
     * service check, then throughput — direct and through the reference.
     *
     * Nothing is deleted, moved or hidden. A stage that cannot measure an address (an Xray leg
     * cannot be chained, a profile does not build) leaves it **without** that marker rather than
     * writing a false failure, and a reference that fails its own preflight is reported as such
     * instead of condemning the group.
     */
    fun runPlan(subscriptionId: Long?) {
        viewModelScope.launch {
            val list = groupOf(subscriptionId)
            if (list.isEmpty()) return@launch
            val testUrl = settings.testUrl.first()
            val checksForPlan = checks.observeChecks().first()
            val reference = referenceServer(subscriptionId).first()

            // 1. Reference preflight: a yardstick that cannot carry traffic is worse than none.
            var chainReference: ServerEntity? = null
            if (reference != null) {
                chainReference = preflight(reference, testUrl)?.let { reference }
            }

            // 2. Direct ping, bounded.
            val semaphore = Semaphore(MAX_CONCURRENT)
            coroutineScope {
                list.map { server -> async { semaphore.withPermit { pingOne(server, testUrl) } } }.awaitAll()
            }

            // 3. The same probe through the reference — the route the address will really be used by.
            val ref = chainReference
            if (ref != null) {
                coroutineScope {
                    list.filter { it.id != ref.id }.map { server ->
                        async { semaphore.withPermit { chainPing(server, ref, testUrl) } }
                    }.awaitAll()
                }
            }

            // 4. Service checks: one marker per check, so the list says *which* checks pass.
            for (check in checksForPlan) {
                coroutineScope {
                    list.map { server -> async { semaphore.withPermit { runCheckOn(server, check) } } }.awaitAll()
                }
            }

            // 5. Throughput, serially: two speed tests at once measure each other.
            for (server in list.sortedBy { it.latencyMs == FAILED_LATENCY }) {
                measureSpeed(server, testUrl)
                if (ref != null && server.id != ref.id) measureReferenceSpeed(server, ref, testUrl)
            }
        }
    }

    /** Marks the reference itself; returns it when it is usable as a yardstick. */
    private suspend fun preflight(reference: ServerEntity, testUrl: String): ServerEntity? {
        val probe = runCatching { ConfigGenerator.probeFor(reference.spec) }.getOrNull()
        if (probe == null) {
            mark(reference.id, MarkerStages.REFERENCE_PREFLIGHT, false, "эталон не собирается этим ядром")
            return null
        }
        val latency = coreApi.urlTest(probe, testUrl, PING_TIMEOUT_MS).getOrNull()
        val speed = coreApi.speedTest(probe, testUrl, SPEED_TIMEOUT_MS).getOrNull()
        val measured = speed != null && (speed.dlBps > 0 || speed.ulBps > 0)
        val answered = latency != null && latency > 0
        val reason = when {
            !answered -> "эталон не ответил на пинг"
            !measured -> "эталон ответил, но данные не прошли"
            else -> ""
        }
        mark(
            reference.id, MarkerStages.REFERENCE_PREFLIGHT, answered && measured, reason,
            latencyMs = latency?.toLong() ?: -1,
            dlBps = speed?.dlBps ?: -1,
            ulBps = speed?.ulBps ?: -1,
        )
        if (!(answered && measured)) return null
        val result = speed ?: return null
        // Its own throughput is the "reference speed" of the yardstick: the number every other
        // row is compared against, and the fastest thing a chain through it can ever be.
        mark(reference.id, MarkerStages.REFERENCE_SPEED, true, "", dlBps = result.dlBps, ulBps = result.ulBps)
        return reference
    }

    private suspend fun chainPing(server: ServerEntity, reference: ServerEntity, testUrl: String) {
        val probe = runCatching { ConfigGenerator.probeForChain(server.spec, reference.spec) }.getOrNull()
        // Undecided, not failed: an Xray leg cannot be dialed through a detour, and a marker here
        // would claim a measurement that never happened.
        if (probe == null) return
        val latency = coreApi.urlTest(probe, testUrl, CHAIN_TIMEOUT_MS).getOrNull()
        val passed = latency != null && latency > 0
        mark(server.id, MarkerStages.CHAIN_PING, passed, if (passed) "" else "нет ответа через эталон", latency?.toLong() ?: -1)
        serverCheckStats.recordCheck(server.id, passed, clock())
    }

    private suspend fun measureReferenceSpeed(server: ServerEntity, reference: ServerEntity, testUrl: String) {
        val probe = runCatching { ConfigGenerator.probeForChain(server.spec, reference.spec) }.getOrNull() ?: return
        val result = coreApi.speedTest(probe, testUrl, SPEED_TIMEOUT_MS).getOrNull()
        val passed = result != null && (result.dlBps > 0 || result.ulBps > 0)
        mark(
            server.id, MarkerStages.REFERENCE_SPEED, passed,
            if (passed) "" else "через эталон данные не прошли",
            dlBps = result?.dlBps ?: -1, ulBps = result?.ulBps ?: -1,
        )
        serverCheckStats.recordCheck(server.id, passed, clock())
    }

    private suspend fun mark(
        serverId: Long,
        stageId: String,
        passed: Boolean,
        reason: String = "",
        latencyMs: Long = -1,
        dlBps: Long = -1,
        ulBps: Long = -1,
    ) {
        markers.save(
            ServerMarker(
                stageId = stageId,
                passed = passed,
                measuredAt = clock(),
                reason = reason,
                latencyMs = latencyMs,
                dlBps = dlBps,
                ulBps = ulBps,
            ),
            serverId,
        )
    }

    /** A service check is only a pass when the core said `ok`; `unknown` never passes (spec 5.1/6.2). */
    private suspend fun markCheck(serverId: Long, check: ServiceCheckEntity, verdict: Verdict, matchedRule: String, status: String) {
        val reason = when (verdict) {
            Verdict.OK -> ""
            else -> listOf(verdict.wire, matchedRule, status).filter { it.isNotBlank() }.joinToString(" · ")
        }
        mark(serverId, MarkerStages.serviceCheck(check.id), verdict == Verdict.OK, reason)
    }

    private fun ServerEntity.toSortable(
        markers: Map<String, ServerMarker>,
        failCount: Long = 0,
        lastCheckAt: Long = 0,
    ) = SortableServer(
        id = id,
        name = name,
        latencyMs = latencyMs.toLong(),
        speedBps = if (dlBps > 0) dlBps else ulBps,
        markers = markers,
        failCount = failCount,
        lastCheckAt = lastCheckAt,
    )

    private fun ServiceCheckEntity.toSpec() = CheckSpec(
        name = name, url = url, method = method, headers = headers, body = body,
        rules = rules, defaultVerdict = defaultVerdict, timeoutMs = timeoutMs,
    )

    /** Снять сервер с ЧС (после ручной перепроверки или пользовательского действия). */
    suspend fun unblacklist(serverId: Long) {
        serverCheckStats.unblacklist(serverId)
    }

    /** Сбросить статистику сервера (проверки, неудачи, ЧС). */
    suspend fun resetStats(serverId: Long) {
        serverCheckStats.resetStats(serverId)
    }

    /** Статистика одного сервера, для показа в строке/модалке. */
    suspend fun statsFor(serverId: Long): ServerCheckStatsEntity? =
        serverCheckStats.getForServer(serverId)

    /** Поток статистики одного сервера, для отображения в строке. */
    fun observeStatsFor(serverId: Long): Flow<ServerCheckStatsEntity?> =
        serverCheckStats.observeForServer(serverId)

    companion object {
        const val MAX_CONCURRENT = 16
        private const val FAILED_LATENCY = -1
        private const val PING_TIMEOUT_MS = 5000
        private const val CHAIN_TIMEOUT_MS = 10000
        private const val SPEED_TIMEOUT_MS = 15000

        fun factory(deps: AppDependencies) = viewModelFactory {
            initializer {
                ServersViewModel(
                    servers = deps.runtime.servers,
                    subscriptions = deps.subscriptions,
                    checks = deps.checks,
                    coreApi = deps.runtime.coreApi,
                    settings = deps.settings,
                    controller = deps.runtime.controller,
                    checkRunner = deps.checkRunner,
                    markers = deps.runtime.markers,
                    serverCheckStats = deps.serverCheckStats,
                )
            }
        }
    }
}
