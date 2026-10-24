package app.phantom.mobile.ui.route

import app.phantom.config.gen.CoreSettings
import app.phantom.config.gen.GenerateInput
import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.config.route.AppsMode
import app.phantom.config.route.RouteSpec
import app.phantom.config.route.RuleSpec
import app.phantom.coreapi.ProbeOutbound
import app.phantom.data.Selection
import app.phantom.data.dao.RuleSetFileDao
import app.phantom.data.entity.RouteProfileEntity
import app.phantom.data.entity.RuleSetFileEntity
import app.phantom.data.model.ManualWatchdogConfig
import app.phantom.data.repo.RouteRepo
import app.phantom.mobile.SettingsAccess
import app.phantom.service.CoreController
import app.phantom.service.CoreStarter
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.test.StandardTestDispatcher
import kotlinx.coroutines.test.advanceUntilIdle
import kotlinx.coroutines.test.resetMain
import kotlinx.coroutines.test.runTest
import kotlinx.coroutines.test.setMain
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

@OptIn(ExperimentalCoroutinesApi::class)
class RouteViewModelTest {

    private val testDispatcher = StandardTestDispatcher()

    @Before fun setUp() = Dispatchers.setMain(testDispatcher)

    @After fun tearDown() = Dispatchers.resetMain()

    @Test fun quickDomainRuleGoesOnTopOfGeoRules() = runTest(testDispatcher) {
        val geoRule = RuleSpec(name = "ru", ruleSet = listOf("geoip-ru"), outbound = "direct")
        val profile = RouteProfileEntity(id = 1, name = "Default", route = RouteSpec(listOf(geoRule)))
        val routes = FakeRouteRepo(listOf(profile))
        val vm = RouteViewModel(1, routes, noOpController(), FakeSettingsAccess(), FakeRuleSetFileDao(), { emptyMap() })
        advanceUntilIdle()

        vm.addQuickRule(QuickRuleKind.DOMAIN, "vk.com", "direct")
        advanceUntilIdle()

        val rules = vm.edit.value.rules
        val quickIndex = rules.indexOfFirst { it.domain.contains("vk.com") }
        val geoIndex = rules.indexOfFirst { it.ruleSet.contains("geoip-ru") }
        assertTrue("quick rule ($quickIndex) must come before the geo rule ($geoIndex)", quickIndex < geoIndex)
    }

    @Test fun activatingRunningProfileRestartsCore() = runTest(testDispatcher) {
        val core = FakeCoreStarter()
        // io = testDispatcher: CoreController's real default (Dispatchers.IO) would cross onto
        // a genuine background thread mid-restart, and its resumption back onto Main.immediate
        // (== testDispatcher here) would then depend on something pumping that scheduler at
        // exactly the right moment — fragile. Keeping everything on one virtual scheduler avoids it.
        val controller = CoreController(core, io = testDispatcher) { input(it) }
        controller.start(5)
        advanceUntilIdle()

        val vm = RouteViewModel(0, FakeRouteRepo(emptyList()), controller, FakeSettingsAccess(), FakeRuleSetFileDao(), { emptyMap() })
        vm.activate(7) // 7 is a route profile id, not a server id — activating it never changes which server runs.
        advanceUntilIdle()

        // A routing profile change restarts the *same* running server (5) under the new config —
        // CoreController.restart() reuses `current.serverId`, it doesn't switch servers.
        assertEquals(listOf("start:5", "stop", "start:5"), core.calls)
    }

    @Test fun skippedProcessRulesAreShown() = runTest(testDispatcher) {
        val profile = RouteProfileEntity(id = 3, name = "Imported", route = RouteSpec(emptyList()), skipped = listOf("proc: chrome.exe"))
        val vm = RouteViewModel(3, FakeRouteRepo(listOf(profile)), noOpController(), FakeSettingsAccess(), FakeRuleSetFileDao(), { emptyMap() })
        advanceUntilIdle()

        assertFalse(vm.edit.value.skipped.isEmpty())
        assertEquals(listOf("proc: chrome.exe"), vm.edit.value.skipped)
    }

    @Test fun ruleSetStatusReflectsManager() = runTest(testDispatcher) {
        val dao = FakeRuleSetFileDao()
        dao.upsert(RuleSetFileEntity(name = "geoip-ru", url = "https://example.com/geoip-ru.srs", localPath = "/data/rs/geoip-ru.srs"))
        val vm = RouteViewModel(0, FakeRouteRepo(emptyList()), noOpController(), FakeSettingsAccess(), dao, { emptyMap() })

        assertEquals(RuleSetStatus.DOWNLOADED, vm.ruleSetStatus("geoip-ru"))
        assertEquals(RuleSetStatus.NOT_DOWNLOADED, vm.ruleSetStatus("geosite-no-file"))
    }

    private fun input(id: Long) = GenerateInput(
        server = ServerSpec(protocol = "vless", name = "S$id", address = "srv$id", port = 443, core = CoreKind.SINGBOX, uuid = "00000000-0000-0000-0000-000000000001"),
        route = RouteSpec(emptyList()),
        settings = CoreSettings(),
        ruleSetFiles = emptyMap(),
        ruleServers = emptyMap(),
        ownPackage = "app.phantom.mobile",
    )

    private fun noOpController() = CoreController(FakeCoreStarter(), io = testDispatcher) { null }

    private class FakeCoreStarter : CoreStarter {
        val calls = mutableListOf<String>()
        override fun start(singbox: String, xray: String?): String? {
            calls += "start:" + (Regex("""srv(\d+)""").find(singbox)?.groupValues?.get(1) ?: "?")
            return null
        }
        override fun stop() { calls += "stop" }
        override fun swap(probe: ProbeOutbound, interrupt: Boolean): String? = null
    }
}

private class FakeRouteRepo(initial: List<RouteProfileEntity>) : RouteRepo {
    private val map = LinkedHashMap<Long, RouteProfileEntity>().apply { initial.forEach { put(it.id, it) } }
    private var nextId = (initial.maxOfOrNull { it.id } ?: 0L) + 1
    private val flow = MutableStateFlow(initial)
    private fun publish() { flow.value = map.values.toList() }

    override fun observeAll(): Flow<List<RouteProfileEntity>> = flow
    override suspend fun getById(id: Long): RouteProfileEntity? = map[id]
    override suspend fun insert(entity: RouteProfileEntity): Long {
        val id = if (entity.id != 0L) entity.id else nextId++
        map[id] = entity.copy(id = id)
        publish()
        return id
    }
    override suspend fun update(entity: RouteProfileEntity) { map[entity.id] = entity; publish() }
    override suspend fun delete(id: Long) { map.remove(id); publish() }
}

private class FakeRuleSetFileDao : RuleSetFileDao {
    private val map = LinkedHashMap<String, RuleSetFileEntity>()
    private val flow = MutableStateFlow<List<RuleSetFileEntity>>(emptyList())
    override fun observeAll(): Flow<List<RuleSetFileEntity>> = flow
    override suspend fun getByName(name: String): RuleSetFileEntity? = map[name]
    override suspend fun upsert(entity: RuleSetFileEntity) { map[entity.name] = entity; flow.value = map.values.toList() }
    override suspend fun deleteByName(name: String) { map.remove(name); flow.value = map.values.toList() }
}

private class FakeSettingsAccess : SettingsAccess {
    override val selection = MutableStateFlow<Selection?>(null)
    override val activeRouteId = MutableStateFlow<Long?>(null)
    override val testUrl = MutableStateFlow("http://cp.cloudflare.com/")
    override val remoteDns = MutableStateFlow("https://8.8.8.8/dns-query")
    override val mtu = MutableStateFlow(1500)
    override val ipv6 = MutableStateFlow(false)
    override val manualWatchdog = MutableStateFlow(ManualWatchdogConfig())

    override suspend fun setSelection(selection: Selection?) {}
    override suspend fun setActiveRoute(id: Long?) { activeRouteId.value = id }
    override suspend fun setTestUrl(url: String) {}
    override suspend fun setRemoteDns(dns: String) {}
    override suspend fun setMtu(mtu: Int): Boolean = true
    override suspend fun setIpv6(enabled: Boolean) {}
    override suspend fun setManualWatchdog(config: ManualWatchdogConfig) {}
    override suspend fun installHwid(): String = "0011223344556677"
}
