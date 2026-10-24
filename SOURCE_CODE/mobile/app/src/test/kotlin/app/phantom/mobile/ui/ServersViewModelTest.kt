package app.phantom.mobile.ui

import app.phantom.checks.CheckRunner
import app.phantom.config.IdentityKey
import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.config.model.Tls
import app.phantom.coreapi.CheckOutcome
import app.phantom.coreapi.CheckSpec
import app.phantom.coreapi.CoreApi
import app.phantom.coreapi.FakeCoreApi
import app.phantom.coreapi.HttpProbeRequest
import app.phantom.coreapi.HttpProbeResponse
import app.phantom.coreapi.ProbeOutbound
import app.phantom.coreapi.SpeedResult
import app.phantom.data.Selection
import app.phantom.data.entity.CheckResultEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.data.model.ManualWatchdogConfig
import app.phantom.data.repo.CheckRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.data.repo.SubscriptionRepo
import app.phantom.mobile.SettingsAccess
import app.phantom.mobile.ui.servers.ServersViewModel
import app.phantom.service.CoreController
import app.phantom.service.CoreStarter
import java.util.concurrent.atomic.AtomicInteger
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.test.StandardTestDispatcher
import kotlinx.coroutines.test.advanceUntilIdle
import kotlinx.coroutines.test.resetMain
import kotlinx.coroutines.test.runTest
import kotlinx.coroutines.test.setMain
import kotlinx.coroutines.yield
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

private const val SUB_ID = 1L

@OptIn(ExperimentalCoroutinesApi::class)
class ServersViewModelTest {

    // Shared with runTest below: viewModelScope resolves to Dispatchers.Main.immediate, so a
    // coroutine it launches only actually runs when *this* scheduler is advanced. A bare
    // `StandardTestDispatcher()` here (its own, unshared scheduler) would let a launched
    // coroutine silently never execute past its first dispatch-point — no failure, just no work.
    private val testDispatcher = StandardTestDispatcher()

    @Before fun setUp() = Dispatchers.setMain(testDispatcher)

    @After fun tearDown() = Dispatchers.resetMain()

    @Test fun pingAllWritesLatencyAndFailures() = runTest(testDispatcher) {
        val s1 = server(1, "srv1")
        val s2 = server(2, "srv2")
        val repo = FakeServerRepo(listOf(s1, s2))
        val fake = FakeCoreApi()
        fake.latency[IdentityKey.of(s1.spec)] = 120
        fake.latency[IdentityKey.of(s2.spec)] = null

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L })
        vm.pingAll(SUB_ID)
        advanceUntilIdle()

        assertEquals(120, repo.getById(s1.id)!!.latencyMs)
        assertEquals(-1, repo.getById(s2.id)!!.latencyMs)
    }

    @Test fun pingAllNeverExceeds16Concurrent() = runTest(testDispatcher) {
        val servers = (1..40L).map { server(it, "srv$it") }
        val repo = FakeServerRepo(servers)
        val tracking = ConcurrencyTrackingCoreApi()

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), tracking, FakeSettingsAccess(), noOpController(), CheckRunner(tracking) { 0L })
        vm.pingAll(SUB_ID)
        advanceUntilIdle()

        assertTrue("maxConcurrent=${tracking.maxConcurrent}", tracking.maxConcurrent <= ServersViewModel.MAX_CONCURRENT)
        // 40 servers over a limit of 16 must actually saturate the limit, not just happen to stay under it.
        assertEquals(ServersViewModel.MAX_CONCURRENT, tracking.maxConcurrent)
    }

    private fun server(id: Long, address: String) = ServerEntity(
        id = id,
        subscriptionId = SUB_ID,
        name = "S$id",
        link = "vless://$address",
        spec = spec(address),
        identityKey = IdentityKey.of(spec(address)),
    )

    private fun spec(address: String) = ServerSpec(
        protocol = "vless", name = address, address = address, port = 443, core = CoreKind.SINGBOX,
        uuid = "00000000-0000-0000-0000-000000000001",
        tls = Tls(security = "tls", sni = "example.com"),
    )

    /** [CoreController] stays `Stopped` throughout these tests — `pingAll`/`pingOne` never touch it. */
    private fun noOpController() = CoreController(object : CoreStarter {
        override fun start(singbox: String, xray: String?): String? = null
        override fun stop() {}
        override fun swap(probe: ProbeOutbound, interrupt: Boolean): String? = null
    }) { null }
}

/** Tracks how many [urlTest] calls are simultaneously in flight, via a real suspension point
 * ([yield]) so a [StandardTestDispatcher] actually interleaves them instead of running each one
 * start-to-finish before the next — [FakeCoreApi] alone never suspends inside a call, so it can't
 * demonstrate the semaphore actually bounds concurrency. */
private class ConcurrencyTrackingCoreApi : CoreApi {
    private val active = AtomicInteger(0)
    var maxConcurrent = 0
        private set

    override suspend fun urlTest(probe: ProbeOutbound, url: String, timeoutMs: Int): Result<Int> {
        val now = active.incrementAndGet()
        if (now > maxConcurrent) maxConcurrent = now
        yield()
        active.decrementAndGet()
        return Result.success(1)
    }

    override suspend fun httpProbe(probe: ProbeOutbound, request: HttpProbeRequest): Result<HttpProbeResponse> = error("not used")
    override suspend fun serviceCheck(probe: ProbeOutbound, check: CheckSpec): Result<CheckOutcome> = error("not used")
    override suspend fun speedTest(probe: ProbeOutbound, url: String, timeoutMs: Int): Result<SpeedResult> = error("not used")
    override suspend fun swapOutbound(probe: ProbeOutbound, interrupt: Boolean): Result<Unit> = error("not used")
}

private class FakeServerRepo(initial: List<ServerEntity>) : ServerRepo {
    private val map = LinkedHashMap<Long, ServerEntity>().apply { initial.forEach { put(it.id, it) } }
    private var nextId = (initial.maxOfOrNull { it.id } ?: 0L) + 1
    private val flow = MutableStateFlow(initial)
    private fun publish() { flow.value = map.values.toList() }

    override fun observeAll(): Flow<List<ServerEntity>> = flow
    override fun observeForSubscription(subscriptionId: Long): Flow<List<ServerEntity>> = flow.map { it.filter { s -> s.subscriptionId == subscriptionId } }
    override suspend fun getForSubscription(subscriptionId: Long): List<ServerEntity> = map.values.filter { it.subscriptionId == subscriptionId }
    override suspend fun getById(id: Long): ServerEntity? = map[id]
    override suspend fun insert(entity: ServerEntity): Long {
        val id = if (entity.id != 0L) entity.id else nextId++
        map[id] = entity.copy(id = id)
        publish()
        return id
    }
    override suspend fun update(entity: ServerEntity) { map[entity.id] = entity; publish() }
    override suspend fun delete(id: Long) { map.remove(id); publish() }
    override suspend fun deleteAll(ids: List<Long>) { ids.forEach { map.remove(it) }; publish() }
    override suspend fun applyMerge(upserts: List<ServerEntity>, removedIds: List<Long>) {
        upserts.forEach { map[it.id] = it }
        removedIds.forEach { map.remove(it) }
        publish()
    }
}

private class FakeSubscriptionRepo : SubscriptionRepo {
    private val flow = MutableStateFlow<List<SubscriptionEntity>>(emptyList())
    override fun observeAll(): Flow<List<SubscriptionEntity>> = flow
    override suspend fun getById(id: Long): SubscriptionEntity? = null
    override suspend fun insert(entity: SubscriptionEntity): Long = 0
    override suspend fun update(entity: SubscriptionEntity) {}
    override suspend fun delete(id: Long) {}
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
    override suspend fun setTestUrl(url: String) {}
    override suspend fun setRemoteDns(dns: String) {}
    override suspend fun setMtu(mtu: Int): Boolean = true
    override suspend fun setIpv6(enabled: Boolean) {}
    override suspend fun setManualWatchdog(config: ManualWatchdogConfig) {}
    override suspend fun installHwid(): String = "0011223344556677"
}
