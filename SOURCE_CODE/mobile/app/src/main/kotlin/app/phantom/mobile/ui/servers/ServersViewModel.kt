package app.phantom.mobile.ui.servers

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import app.phantom.checks.CheckRunner
import app.phantom.checks.CheckTarget
import app.phantom.config.gen.ConfigGenerator
import app.phantom.coreapi.CheckSpec
import app.phantom.coreapi.CoreApi
import app.phantom.data.Selection
import app.phantom.data.entity.CheckResultEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.data.repo.CheckRepo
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
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit

/** Servers list + actions (spec 10 p.2): tabs by subscription, ping all, select, run a check,
 * speed test, all bounded to at most [MAX_CONCURRENT] calls in flight through the core. */
class ServersViewModel(
    private val servers: ServerRepo,
    private val subscriptions: SubscriptionRepo,
    private val checks: CheckRepo,
    private val coreApi: CoreApi,
    private val settings: SettingsAccess,
    private val controller: CoreController,
    private val checkRunner: CheckRunner,
) : ViewModel() {

    val subscriptionsList = subscriptions.observeAll().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList<SubscriptionEntity>())
    val checksList = checks.observeChecks().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList<ServiceCheckEntity>())

    /** The manually selected server, so the list can mark it; null for none or an auto mode. */
    val selectedServerId = settings.selection.map { (it as? Selection.Server)?.id }
        .stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), null)

    /** `null` means the "без подписки" tab: hand-added or rule-produced servers (spec 5.1 `Server`). */
    fun serversFor(subscriptionId: Long?): Flow<List<ServerEntity>> =
        if (subscriptionId != null) {
            servers.observeForSubscription(subscriptionId)
        } else {
            servers.observeAll().map { list -> list.filter { it.subscriptionId == null } }
        }

    fun resultsFor(serverId: Long): Flow<List<CheckResultEntity>> = checks.observeResultsForServer(serverId)

    /** The servers of one tab, as [serversFor] shows them: `null` is the "без подписки" tab. */
    private suspend fun groupOf(subscriptionId: Long?): List<ServerEntity> =
        if (subscriptionId != null) servers.getForSubscription(subscriptionId) else serversFor(null).first()

    /** Fire-and-forget: pings every server of the tab ([subscriptionId], `null` = "без подписки"),
     * writing `latencyMs`/`latencyAt` (spec 6.2: upped, -1 on failure), at most [MAX_CONCURRENT] in
     * flight at once. */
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
        val latency = probe?.let { coreApi.urlTest(it, testUrl, PING_TIMEOUT_MS).getOrNull() }
        // Re-read: a speed test of the same group may have written this row meanwhile.
        val current = servers.getById(server.id) ?: return
        servers.update(current.copy(latencyMs = latency ?: FAILED_LATENCY, latencyAt = System.currentTimeMillis()))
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
                at = System.currentTimeMillis(),
            ),
        )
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
        servers.update(current.copy(dlBps = result?.dlBps ?: 0, ulBps = result?.ulBps ?: 0, speedAt = System.currentTimeMillis()))
    }

    private fun ServiceCheckEntity.toSpec() = CheckSpec(
        name = name, url = url, method = method, headers = headers, body = body,
        rules = rules, defaultVerdict = defaultVerdict, timeoutMs = timeoutMs,
    )

    companion object {
        const val MAX_CONCURRENT = 16
        private const val FAILED_LATENCY = -1
        private const val PING_TIMEOUT_MS = 5000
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
                )
            }
        }
    }
}
