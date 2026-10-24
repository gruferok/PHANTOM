package app.phantom.mobile.ui.settings

import app.phantom.config.gen.CoreSettings
import app.phantom.config.gen.GenerateInput
import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.config.route.RouteSpec
import app.phantom.coreapi.ProbeOutbound
import app.phantom.data.Selection
import app.phantom.data.entity.CheckResultEntity
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.data.model.ManualWatchdogConfig
import app.phantom.data.repo.CheckRepo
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
class SettingsViewModelTest {

    private val testDispatcher = StandardTestDispatcher()

    @Before fun setUp() = Dispatchers.setMain(testDispatcher)

    @After fun tearDown() = Dispatchers.resetMain()

    @Test fun mtuChangeWhileRunningRestartsCore() = runTest(testDispatcher) {
        val core = FakeCoreStarter()
        val controller = CoreController(core, io = testDispatcher) { input(it) }
        controller.start(1)
        advanceUntilIdle()

        val vm = SettingsViewModel(FakeSettingsAccess(), controller, FakeCheckRepo())
        vm.setMtu(1400)
        advanceUntilIdle()

        assertEquals(listOf("start:1", "stop", "start:1"), core.calls)
    }

    @Test fun mtuChangeWhileStoppedDoesNotRestart() = runTest(testDispatcher) {
        val core = FakeCoreStarter()
        val controller = CoreController(core, io = testDispatcher) { input(it) }

        val vm = SettingsViewModel(FakeSettingsAccess(), controller, FakeCheckRepo())
        vm.setMtu(1400)
        advanceUntilIdle()

        assertTrue(core.calls.isEmpty())
    }

    @Test fun mtuOutOfRangeIsNotSaved() = runTest(testDispatcher) {
        val settings = FakeSettingsAccess()
        val controller = CoreController(FakeCoreStarter(), io = testDispatcher) { input(it) }
        val vm = SettingsViewModel(settings, controller, FakeCheckRepo())

        vm.setMtu(100) // below 576
        advanceUntilIdle()
        assertEquals(1500, vm.mtu.value)

        vm.setMtu(20000) // above 9000
        advanceUntilIdle()
        assertEquals(1500, vm.mtu.value)
    }

    @Test fun mtuOutOfRangeWhileRunningDoesNotRestartEither() = runTest(testDispatcher) {
        val core = FakeCoreStarter()
        val controller = CoreController(core, io = testDispatcher) { input(it) }
        controller.start(1)
        advanceUntilIdle()
        core.calls.clear()

        val vm = SettingsViewModel(FakeSettingsAccess(), controller, FakeCheckRepo())
        vm.setMtu(100)
        advanceUntilIdle()

        assertFalse("a rejected MTU must not trigger a restart", core.calls.contains("stop"))
    }

    @Test fun validRemoteDnsFormsAreAccepted() {
        assertTrue(SettingsViewModel.isValidRemoteDns("https://dns.google/dns-query"))
        assertTrue(SettingsViewModel.isValidRemoteDns("tls://8.8.8.8"))
        assertTrue(SettingsViewModel.isValidRemoteDns("udp://8.8.8.8"))
        assertTrue(SettingsViewModel.isValidRemoteDns("http://dns.example/dns-query"))
    }

    @Test fun malformedRemoteDnsIsRejected() {
        assertFalse(SettingsViewModel.isValidRemoteDns("8.8.8.8"))
        assertFalse(SettingsViewModel.isValidRemoteDns("dns.google"))
        assertFalse(SettingsViewModel.isValidRemoteDns(""))
        assertFalse(SettingsViewModel.isValidRemoteDns("ftp://8.8.8.8"))
    }

    @Test fun malformedRemoteDnsIsNotSavedAndDoesNotRestart() = runTest(testDispatcher) {
        val core = FakeCoreStarter()
        val controller = CoreController(core, io = testDispatcher) { input(it) }
        controller.start(1)
        advanceUntilIdle()
        core.calls.clear()

        val settings = FakeSettingsAccess()
        val vm = SettingsViewModel(settings, controller, FakeCheckRepo())
        vm.setRemoteDns("not a dns url")
        advanceUntilIdle()

        assertEquals("https://8.8.8.8/dns-query", vm.remoteDns.value)
        assertTrue("a rejected DNS value must not trigger a restart", core.calls.isEmpty())
    }

    private fun input(id: Long) = GenerateInput(
        server = ServerSpec(protocol = "vless", name = "S$id", address = "srv$id", port = 443, core = CoreKind.SINGBOX, uuid = "00000000-0000-0000-0000-000000000001"),
        route = RouteSpec(emptyList()),
        settings = CoreSettings(),
        ruleSetFiles = emptyMap(),
        ruleServers = emptyMap(),
        ownPackage = "app.phantom.mobile",
    )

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

/** Mirrors [app.phantom.data.SettingsStore]'s own 576..9000 MTU range check, so the "out of
 * range" test exercises the same accept/reject contract [app.phantom.mobile.StoreSettingsAccess]
 * passes through. */
private class FakeSettingsAccess : SettingsAccess {
    override val selection = MutableStateFlow<Selection?>(null)
    override val activeRouteId = MutableStateFlow<Long?>(null)
    override val testUrl = MutableStateFlow("http://cp.cloudflare.com/")
    override val remoteDns = MutableStateFlow("https://8.8.8.8/dns-query")
    override val mtu = MutableStateFlow(1500)
    override val ipv6 = MutableStateFlow(false)
    override val manualWatchdog = MutableStateFlow(ManualWatchdogConfig())

    override suspend fun setSelection(selection: Selection?) {}
    override suspend fun setActiveRoute(id: Long?) {}
    override suspend fun setTestUrl(url: String) { testUrl.value = url }
    override suspend fun setRemoteDns(dns: String) { remoteDns.value = dns }
    override suspend fun setMtu(mtu: Int): Boolean {
        if (mtu !in 576..9000) return false
        this.mtu.value = mtu
        return true
    }
    override suspend fun setIpv6(enabled: Boolean) { ipv6.value = enabled }
    override suspend fun setManualWatchdog(config: ManualWatchdogConfig) { manualWatchdog.value = config }
    override suspend fun installHwid(): String = "0011223344556677"
}

private class FakeCheckRepo : CheckRepo {
    private val checksFlow = MutableStateFlow<List<ServiceCheckEntity>>(emptyList())
    override fun observeChecks(): Flow<List<ServiceCheckEntity>> = checksFlow
    override suspend fun getCheck(id: Long): ServiceCheckEntity? = null
    override suspend fun insertCheck(entity: ServiceCheckEntity): Long = 0
    override suspend fun updateCheck(entity: ServiceCheckEntity) {}
    override suspend fun deleteCheck(id: Long) {}
    override suspend fun recordResult(result: CheckResultEntity) {}
    override suspend fun resultsForServer(serverId: Long): List<CheckResultEntity> = emptyList()
    override fun observeResultsForServer(serverId: Long): Flow<List<CheckResultEntity>> = MutableStateFlow(emptyList())
}
