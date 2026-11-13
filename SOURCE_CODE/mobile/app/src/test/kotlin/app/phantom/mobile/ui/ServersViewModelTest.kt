package app.phantom.mobile.ui

import app.phantom.checks.CheckRunner
import app.phantom.checks.MarkerStages
import app.phantom.checks.ServerMarker
import app.phantom.checks.ServerSort
import app.phantom.checks.ServerSorting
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
import app.phantom.data.repo.MarkerRepo
import app.phantom.data.repo.ServerCheckStatsRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.data.repo.SubscriptionRepo
import app.phantom.mobile.SettingsAccess
import app.phantom.mobile.ui.servers.ServersViewModel
import app.phantom.service.CoreController
import app.phantom.service.CoreStarter
import java.util.concurrent.atomic.AtomicInteger
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.test.StandardTestDispatcher
import kotlinx.coroutines.test.advanceUntilIdle
import kotlinx.coroutines.test.resetMain
import kotlinx.coroutines.test.runCurrent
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

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, FakeMarkerRepo(), FakeServerCheckStatsRepo())
        vm.pingAll(SUB_ID)
        advanceUntilIdle()

        assertEquals(120, repo.getById(s1.id)!!.latencyMs)
        assertEquals(-1, repo.getById(s2.id)!!.latencyMs)
    }

    @Test fun pingAllNeverExceeds16Concurrent() = runTest(testDispatcher) {
        val servers = (1..40L).map { server(it, "srv$it") }
        val repo = FakeServerRepo(servers)
        val tracking = ConcurrencyTrackingCoreApi()

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), tracking, FakeSettingsAccess(), noOpController(), CheckRunner(tracking) { 0L }, FakeMarkerRepo(), FakeServerCheckStatsRepo())
        vm.pingAll(SUB_ID)
        advanceUntilIdle()

        assertTrue("maxConcurrent=${tracking.maxConcurrent}", tracking.maxConcurrent <= ServersViewModel.MAX_CONCURRENT)
        // 40 servers over a limit of 16 must actually saturate the limit, not just happen to stay under it.
        assertEquals(ServersViewModel.MAX_CONCURRENT, tracking.maxConcurrent)
    }

    @Test fun pingAllWritesDirectPingMarkersAndNeverRemovesRows() = runTest(testDispatcher) {
        val s1 = server(1, "srv1")
        val s2 = server(2, "srv2")
        val repo = FakeServerRepo(listOf(s1, s2))
        val fake = FakeCoreApi()
        fake.latency[IdentityKey.of(s1.spec)] = 90
        fake.latency[IdentityKey.of(s2.spec)] = null
        val markers = FakeMarkerRepo()

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, FakeServerCheckStatsRepo())
        vm.pingAll(SUB_ID)
        advanceUntilIdle()

        assertTrue(markers.markersOf(1)[MarkerStages.DIRECT_PING]!!.passed)
        val failed = markers.markersOf(2)[MarkerStages.DIRECT_PING]!!
        assertEquals(false, failed.passed)
        assertTrue("a failed ping carries a reason", failed.reason.isNotBlank())
        // Non-destructive: both rows are still there, and the failure is a marker, not a removal.
        assertEquals(2, repo.getForSubscription(SUB_ID).size)
    }

    @Test fun serversForSortsByReferenceSpeedMarker() = runTest(testDispatcher) {
        val slow = server(1, "slow")
        val fast = server(2, "fast")
        val untested = server(3, "untested")
        val repo = FakeServerRepo(listOf(slow, fast, untested))
        val markers = FakeMarkerRepo()
        markers.save(ServerMarker(MarkerStages.REFERENCE_SPEED, true, 1L, dlBps = 5_000_000), slow.id)
        markers.save(ServerMarker(MarkerStages.REFERENCE_SPEED, true, 1L, dlBps = 50_000_000), fast.id)
        val fake = FakeCoreApi()
        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, FakeServerCheckStatsRepo())

        vm.setSort(ServerSort.Marker(MarkerStages.REFERENCE_SPEED))
        advanceUntilIdle()

        val sorted = vm.serversFor(SUB_ID).first()
        assertEquals(listOf(2L, 1L, 3L), sorted.map { it.id })
    }

    @Test fun runPlanMarksEveryStageAndKeepsEveryAddress() = runTest(testDispatcher) {
        val reference = server(10, "ref")
        val good = server(1, "good")
        val bad = server(2, "bad")
        val repo = FakeServerRepo(listOf(reference, good, bad))
        val fake = FakeCoreApi()
        fake.latency[IdentityKey.of(reference.spec)] = 20
        fake.speed[IdentityKey.of(reference.spec)] = SpeedResult(dlBps = 80_000_000, ulBps = 20_000_000)
        fake.latency[IdentityKey.of(good.spec)] = 60
        fake.speed[IdentityKey.of(good.spec)] = SpeedResult(dlBps = 40_000_000, ulBps = 10_000_000)
        fake.latency[IdentityKey.of(bad.spec)] = null
        fake.speed[IdentityKey.of(bad.spec)] = null
        val markers = FakeMarkerRepo()
        val subs = FakeSubscriptionRepo(listOf(SubscriptionEntity(id = SUB_ID, name = "sub", url = "https://example.com/sub", referenceServerId = reference.id)))

        val vm = ServersViewModel(repo, subs, FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, FakeServerCheckStatsRepo())
        vm.runPlan(SUB_ID)
        advanceUntilIdle()

        // The reference proves itself, and its own throughput is its reference-speed marker.
        assertTrue(markers.markersOf(reference.id)[MarkerStages.REFERENCE_PREFLIGHT]!!.passed)
        assertTrue(markers.markersOf(reference.id)[MarkerStages.REFERENCE_SPEED]!!.passed)
        // Both tested addresses keep a marker each; nothing was deleted.
        assertEquals(3, repo.getForSubscription(SUB_ID).size)
        assertEquals(false, markers.markersOf(bad.id)[MarkerStages.DIRECT_PING]!!.passed)
        assertEquals(true, markers.markersOf(good.id)[MarkerStages.SPEED]!!.passed)
    }

    @Test fun aBrokenReferenceIsReportedInsteadOfCondemningTheGroup() = runTest(testDispatcher) {
        val reference = server(10, "ref")
        val survivor = server(1, "alive")
        val repo = FakeServerRepo(listOf(reference, survivor))
        val fake = FakeCoreApi()
        // The reference does not answer; the survivor pings fine.
        fake.latency[IdentityKey.of(reference.spec)] = null
        fake.latency[IdentityKey.of(survivor.spec)] = 35
        val markers = FakeMarkerRepo()
        val subs = FakeSubscriptionRepo(listOf(SubscriptionEntity(id = SUB_ID, name = "sub", url = "https://example.com/sub", referenceServerId = reference.id)))

        val vm = ServersViewModel(repo, subs, FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, FakeServerCheckStatsRepo())
        vm.runPlan(SUB_ID)
        advanceUntilIdle()

        assertEquals(false, markers.markersOf(reference.id)[MarkerStages.REFERENCE_PREFLIGHT]!!.passed)
        // No chain marker was invented for the survivor: the stage could not run, so it stays unmeasured.
        assertEquals(null, markers.markersOf(survivor.id)[MarkerStages.CHAIN_PING])
        assertEquals(true, markers.markersOf(survivor.id)[MarkerStages.DIRECT_PING]!!.passed)
    }

    @Test fun aStoredSortIsRestored() = runTest(testDispatcher) {
        val repo = FakeServerRepo(listOf(server(1, "srv1")))
        val settings = FakeSettingsAccess(MutableStateFlow(ServerSorting.spell(ServerSort.Latency)))
        val fake = FakeCoreApi()
        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, settings, noOpController(), CheckRunner(fake) { 0L }, FakeMarkerRepo(), FakeServerCheckStatsRepo())
        advanceUntilIdle()

        assertEquals(ServerSort.Latency, vm.sort.value)
    }

    @Test fun aSortChosenWhileTheSettingWasStillLoadingWins() = runTest(testDispatcher) {
        val repo = FakeServerRepo(listOf(server(1, "srv1")))
        val late = flow {
            // Slow enough that the user opens the sort sheet first, exactly as on a cold start.
            delay(50)
            emit(ServerSorting.spell(ServerSort.Latency))
        }
        val settings = FakeSettingsAccess(late)
        val fake = FakeCoreApi()
        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, settings, noOpController(), CheckRunner(fake) { 0L }, FakeMarkerRepo(), FakeServerCheckStatsRepo())

        // Let the stored read start and park on its delay, so the choice below genuinely races it.
        runCurrent()
        vm.setSort(ServerSort.Name)
        advanceUntilIdle()

        // The stored value arriving late must not undo a choice the user already made…
        assertEquals(ServerSort.Name, vm.sort.value)
        // …and the choice is what gets persisted.
        assertEquals(ServerSorting.spell(ServerSort.Name), settings.savedSort)
    }

    @Test fun aPlannedRunUsesTheReferenceWithoutTheScreenCollectingFirst() = runTest(testDispatcher) {
        // The reference is resolved from the repository, not from a `WhileSubscribed` state
        // holder: a plan started from a notification or before the screen is drawn must still
        // find it, otherwise every chained stage is silently skipped.
        val reference = server(10, "ref")
        val target = server(1, "target")
        val repo = FakeServerRepo(listOf(reference, target))
        val subs = FakeSubscriptionRepo(listOf(SubscriptionEntity(id = SUB_ID, name = "sub", url = "https://example.com/s", referenceServerId = reference.id)))
        val fake = FakeCoreApi()
        fake.latency[IdentityKey.of(reference.spec)] = 15
        fake.speed[IdentityKey.of(reference.spec)] = SpeedResult(dlBps = 70_000_000, ulBps = 10_000_000)
        fake.latency[IdentityKey.of(target.spec)] = 40
        val markers = FakeMarkerRepo()
        val vm = ServersViewModel(repo, subs, FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, FakeServerCheckStatsRepo())

        // One-shot read only — nothing is collecting `subscriptionsList`.
        assertEquals(reference.id, vm.referenceServer(SUB_ID).first()?.id)
        vm.runPlan(SUB_ID)
        advanceUntilIdle()

        assertTrue(markers.markersOf(target.id)[MarkerStages.CHAIN_PING]?.passed == true)
    }

    @Test fun referenceBelongsToAnySubscription() = runTest(testDispatcher) {
        val foreign = server(7, "foreign").copy(subscriptionId = 99L)
        val mine = server(1, "mine")
        val repo = FakeServerRepo(listOf(foreign, mine))
        val subs = FakeSubscriptionRepo(
            listOf(
                SubscriptionEntity(id = SUB_ID, name = "mine", url = "https://example.com/a"),
                SubscriptionEntity(id = 99L, name = "other", url = "https://example.com/b"),
            ),
        )
        val fake = FakeCoreApi()
        val vm = ServersViewModel(repo, subs, FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, FakeMarkerRepo(), FakeServerCheckStatsRepo())

        vm.setReference(SUB_ID, foreign.id)
        advanceUntilIdle()

        assertEquals(foreign.id, subs.getById(SUB_ID)!!.referenceServerId)
        assertEquals(foreign.id, vm.referenceServer(SUB_ID).first()?.id)
    }

    @Test fun autoBlacklistAfterThreeFailuresThenSuccessClearsIt() = runTest(testDispatcher) {
        val s1 = server(1, "srv1")
        val repo = FakeServerRepo(listOf(s1))
        val stats = FakeServerCheckStatsRepo()
        val fake = FakeCoreApi()

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, FakeMarkerRepo(), stats)

        // 1st and 2nd failure — not yet blacklisted (threshold = 3).
        vm.pingOne(s1.id)
        advanceUntilIdle()
        assertEquals(1, stats.getForServer(s1.id)!!.failCount)
        assertEquals(false, stats.getForServer(s1.id)!!.isBlacklisted)

        vm.pingOne(s1.id)
        advanceUntilIdle()
        assertEquals(2, stats.getForServer(s1.id)!!.failCount)
        assertEquals(false, stats.getForServer(s1.id)!!.isBlacklisted)

        // 3rd failure — blacklisted.
        vm.pingOne(s1.id)
        advanceUntilIdle()
        val stats3 = stats.getForServer(s1.id)!!
        assertEquals(3, stats3.failCount)
        assertEquals(true, stats3.isBlacklisted)
        assertEquals("fail_count_reached_3", stats3.blacklistReason)

        // Success — failCount reset, blacklist cleared, reason cleared.
        fake.latency[IdentityKey.of(s1.spec)] = 50
        vm.pingOne(s1.id)
        advanceUntilIdle()
        val statsAfter = stats.getForServer(s1.id)!!
        assertEquals(0, statsAfter.failCount)
        assertEquals(false, statsAfter.isBlacklisted)
        assertEquals(null, statsAfter.blacklistReason)
    }

    @Test fun filterBlacklistedOnlyShowsOnlyBlacklisted() = runTest(testDispatcher) {
        val clean = server(1, "clean")
        val dirty = server(2, "dirty")
        val repo = FakeServerRepo(listOf(clean, dirty))
        val stats = FakeServerCheckStatsRepo()
        val fake = FakeCoreApi()
        val markers = FakeMarkerRepo()

        // Blacklist server 2 manually.
        stats.state.value = stats.state.value + (
            2L to ServerCheckStatsEntity(serverId = 2L, checkCount = 3, failCount = 3, lastCheckAt = 100, isBlacklisted = true, blacklistReason = "manual")
        )

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, stats)

        vm.setFilter { it.copy(showOnlyBlacklisted = true) }
        advanceUntilIdle()

        val filtered = vm.serversFor(SUB_ID).first()
        assertEquals(listOf(2L), filtered.map { it.id })
    }

    @Test fun filterMinFailCountShowsOnlyServersWithEnoughFailures() = runTest(testDispatcher) {
        val s1 = server(1, "srv1")
        val s2 = server(2, "srv2")
        val repo = FakeServerRepo(listOf(s1, s2))
        val stats = FakeServerCheckStatsRepo()
        val fake = FakeCoreApi()
        val markers = FakeMarkerRepo()

        stats.state.value = stats.state.value + (
            1L to ServerCheckStatsEntity(serverId = 1L, checkCount = 1, failCount = 1, lastCheckAt = 100, isBlacklisted = false, blacklistReason = null)
        )
        stats.state.value = stats.state.value + (
            2L to ServerCheckStatsEntity(serverId = 2L, checkCount = 5, failCount = 5, lastCheckAt = 200, isBlacklisted = true, blacklistReason = "fail_count_reached_3")
        )

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, stats)

        vm.setFilter { it.copy(minFailCount = 3) }
        advanceUntilIdle()

        val filtered = vm.serversFor(SUB_ID).first()
        assertEquals(listOf(2L), filtered.map { it.id })
    }

    @Test fun filterCombinesCriteriaWithAndLogic() = runTest(testDispatcher) {
        val s1 = server(1, "srv1")
        val s2 = server(2, "srv2")
        val repo = FakeServerRepo(listOf(s1, s2))
        val stats = FakeServerCheckStatsRepo()
        val fake = FakeCoreApi()
        val markers = FakeMarkerRepo()

        // s1: blacklisted + 5 failures; s2: not blacklisted + 1 failure
        stats.state.value = stats.state.value + (
            1L to ServerCheckStatsEntity(serverId = 1L, checkCount = 5, failCount = 5, lastCheckAt = 100, isBlacklisted = true, blacklistReason = "auto")
        )
        stats.state.value = stats.state.value + (
            2L to ServerCheckStatsEntity(serverId = 2L, checkCount = 1, failCount = 1, lastCheckAt = 200, isBlacklisted = false, blacklistReason = null)
        )

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, stats)

        // Both filters enabled: blacklistedOnly AND minFailCount >= 3 → only s1 matches both.
        vm.setFilter { it.copy(showOnlyBlacklisted = true, minFailCount = 3) }
        advanceUntilIdle()

        val filtered = vm.serversFor(SUB_ID).first()
        assertEquals(listOf(1L), filtered.map { it.id })
    }

    @Test fun clearFiltersRemovesAllFilters() = runTest(testDispatcher) {
        val s1 = server(1, "srv1")
        val s2 = server(2, "srv2")
        val repo = FakeServerRepo(listOf(s1, s2))
        val stats = FakeServerCheckStatsRepo()
        val fake = FakeCoreApi()
        val markers = FakeMarkerRepo()

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, stats)

        vm.setFilter { it.copy(showOnlyBlacklisted = true) }
        advanceUntilIdle()
        assertEquals(true, vm.serverFilter.value.showOnlyBlacklisted)

        vm.clearFilters()
        advanceUntilIdle()
        assertEquals(ServerFilter(), vm.serverFilter.value)
    }

    @Test fun sortByFailCountPutsWorkingServersFirst() = runTest(testDispatcher) {
        val working = server(1, "working")
        val failing = server(2, "failing")
        val repo = FakeServerRepo(listOf(working, failing))
        val stats = FakeServerCheckStatsRepo()
        val fake = FakeCoreApi()
        val markers = FakeMarkerRepo()

        stats.state.value = stats.state.value + (
            1L to ServerCheckStatsEntity(serverId = 1L, checkCount = 1, failCount = 0, lastCheckAt = 100, isBlacklisted = false, blacklistReason = null)
        )
        stats.state.value = stats.state.value + (
            2L to ServerCheckStatsEntity(serverId = 2L, checkCount = 5, failCount = 5, lastCheckAt = 200, isBlacklisted = true, blacklistReason = "auto")
        )

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, stats)

        vm.setSort(ServerSort.FailCount)
        advanceUntilIdle()

        val sorted = vm.serversFor(SUB_ID).first()
        assertEquals(listOf(1L, 2L), sorted.map { it.id })
    }

    @Test fun sortByLastCheckAtPutsRecentlyCheckedFirst() = runTest(testDispatcher) {
        val old = server(1, "old")
        val recent = server(2, "recent")
        val repo = FakeServerRepo(listOf(old, recent))
        val stats = FakeServerCheckStatsRepo()
        val fake = FakeCoreApi()
        val markers = FakeMarkerRepo()

        stats.state.value = stats.state.value + (
            1L to ServerCheckStatsEntity(serverId = 1L, checkCount = 1, failCount = 0, lastCheckAt = 100, isBlacklisted = false, blacklistReason = null)
        )
        stats.state.value = stats.state.value + (
            2L to ServerCheckStatsEntity(serverId = 2L, checkCount = 1, failCount = 0, lastCheckAt = 999999, isBlacklisted = false, blacklistReason = null)
        )

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, stats)

        vm.setSort(ServerSort.LastCheckAt)
        advanceUntilIdle()

        val sorted = vm.serversFor(SUB_ID).first()
        assertEquals(listOf(2L, 1L), sorted.map { it.id })
    }

    @Test fun unblacklistRemovesBlacklistFlag() = runTest(testDispatcher) {
        val s1 = server(1, "srv1")
        val repo = FakeServerRepo(listOf(s1))
        val stats = FakeServerCheckStatsRepo()
        val fake = FakeCoreApi()
        val markers = FakeMarkerRepo()

        stats.state.value = stats.state.value + (
            1L to ServerCheckStatsEntity(serverId = 1L, checkCount = 3, failCount = 3, lastCheckAt = 100, isBlacklisted = true, blacklistReason = "fail_count_reached_3")
        )

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, stats)

        vm.unblacklist(s1.id)
        advanceUntilIdle()

        val after = stats.getForServer(s1.id)!!
        assertEquals(false, after.isBlacklisted)
        assertEquals(null, after.blacklistReason)
    }

    @Test fun wireGuardPingDoesNotRecordCheck() = runTest(testDispatcher) {
        // WireGuard не поддерживается ConfigGenerator.probeFor — probe == null,
        // recordCheck вызываться не должен, сервер не улетает в ЧС.
        val wgSpec = ServerSpec(
            protocol = "wireguard", name = "wg1", address = "10.0.0.1", port = 51820, core = CoreKind.SINGBOX,
            uuid = "00000000-0000-0000-0000-000000000002",
            tls = Tls(security = "tls", sni = "example.com"),
        )
        val wgSrv = ServerEntity(
            id = 1L, subscriptionId = SUB_ID, name = "wg1",
            link = "wireguard://10.0.0.1", spec = wgSpec,
            identityKey = IdentityKey.of(wgSpec),
        )
        val repo = FakeServerRepo(listOf(wgSrv))
        val stats = FakeServerCheckStatsRepo()
        val fake = FakeCoreApi()
        val markers = FakeMarkerRepo()

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, stats)
        vm.pingOne(wgSrv.id)
        advanceUntilIdle()

        // recordCheck не вызывался — статистики нет вообще.
        assertEquals(null, stats.getForServer(wgSrv.id))
    }

    @Test fun resetStatsClearsEverything() = runTest(testDispatcher) {
        val s1 = server(1, "srv1")
        val repo = FakeServerRepo(listOf(s1))
        val stats = FakeServerCheckStatsRepo()
        val fake = FakeCoreApi()
        val markers = FakeMarkerRepo()

        stats.state.value = stats.state.value + (
            1L to ServerCheckStatsEntity(serverId = 1L, checkCount = 5, failCount = 3, lastCheckAt = 100, isBlacklisted = true, blacklistReason = "fail_count_reached_3")
        )

        val vm = ServersViewModel(repo, FakeSubscriptionRepo(), FakeCheckRepo(), fake, FakeSettingsAccess(), noOpController(), CheckRunner(fake) { 0L }, markers, stats)
        vm.resetStats(s1.id)
        advanceUntilIdle()

        // Статистика полностью удалена, ЧС снята.
        assertEquals(null, stats.getForServer(s1.id))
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

private class FakeSubscriptionRepo(initial: List<SubscriptionEntity> = emptyList()) : SubscriptionRepo {
    private val flow = MutableStateFlow(initial)
    override fun observeAll(): Flow<List<SubscriptionEntity>> = flow
    override suspend fun getById(id: Long): SubscriptionEntity? = flow.value.firstOrNull { it.id == id }
    override suspend fun insert(entity: SubscriptionEntity): Long {
        val id = if (entity.id != 0L) entity.id else (flow.value.maxOfOrNull { it.id } ?: 0L) + 1
        flow.value = flow.value + entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: SubscriptionEntity) {
        flow.value = flow.value.map { if (it.id == entity.id) entity else it }
    }
    override suspend fun delete(id: Long) { flow.value = flow.value.filterNot { it.id == id } }
}

/** Markers kept in memory; the same contract the Room repository implements. */
private class FakeMarkerRepo : MarkerRepo {
    private val state = MutableStateFlow<Map<Long, Map<String, ServerMarker>>>(emptyMap())

    override fun observeAll(): Flow<Map<Long, Map<String, ServerMarker>>> = state
    override fun observeForServer(serverId: Long): Flow<Map<String, ServerMarker>> =
        state.map { it[serverId].orEmpty() }

    override suspend fun forServer(serverId: Long): Map<String, ServerMarker> = state.value[serverId].orEmpty()

    override suspend fun save(marker: ServerMarker, serverId: Long) {
        state.value = state.value + (serverId to (state.value[serverId].orEmpty() + (marker.stageId to marker)))
    }

    override suspend fun saveAll(markers: List<Pair<Long, ServerMarker>>) {
        markers.forEach { (serverId, marker) -> save(marker, serverId) }
    }

    override suspend fun clearForServer(serverId: Long) { state.value = state.value - serverId }

    override suspend fun clearStage(serverId: Long, stageId: String) {
        val ofServer = state.value[serverId].orEmpty() - stageId
        state.value = state.value + (serverId to ofServer)
    }

    fun markersOf(serverId: Long): Map<String, ServerMarker> = state.value[serverId].orEmpty()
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

private class FakeSettingsAccess(
    /** Replaces the stored sort. A `MutableStateFlow` here would answer before the ViewModel's
     * `init` even runs; a caller passes a slow flow to reproduce a setting that arrives late. */
    override val serverSort: Flow<String> = MutableStateFlow(""),
) : SettingsAccess {
    override val selection = MutableStateFlow<Selection?>(null)
    override val activeRouteId = MutableStateFlow<Long?>(null)
    override val testUrl = MutableStateFlow("http://cp.cloudflare.com/")
    override val remoteDns = MutableStateFlow("https://8.8.8.8/dns-query")
    override val mtu = MutableStateFlow(1500)
    override val ipv6 = MutableStateFlow(false)
    override val manualWatchdog = MutableStateFlow(ManualWatchdogConfig())
    override val manualReferenceServerId = MutableStateFlow<Long?>(null)

    /** What the ViewModel asked to persist, so a test can check it wrote the user's choice. */
    var savedSort: String? = null
        private set

    override suspend fun setSelection(selection: Selection?) {}
    override suspend fun setActiveRoute(id: Long?) {}
    override suspend fun setTestUrl(url: String) {}
    override suspend fun setRemoteDns(dns: String) {}
    override suspend fun setMtu(mtu: Int): Boolean = true
    override suspend fun setIpv6(enabled: Boolean) {}
    override suspend fun setManualWatchdog(config: ManualWatchdogConfig) {}
    override suspend fun setManualReferenceServerId(id: Long?) {}
    override suspend fun setServerSort(sort: String) { savedSort = sort }
    override suspend fun installHwid(): String = "0011223344556677"
}

/** In-memory check-stats repo for tests. */
private class FakeServerCheckStatsRepo : ServerCheckStatsRepo {
    private val state = MutableStateFlow<Map<Long, ServerCheckStatsEntity>>(emptyMap())

    override suspend fun getForServer(serverId: Long): ServerCheckStatsEntity? =
        state.value[serverId]

    override fun observeForServer(serverId: Long): Flow<ServerCheckStatsEntity?> =
        state.map { it[serverId] }

    override fun observeBlacklisted(): Flow<List<ServerCheckStatsEntity>> =
        state.map { it.values.filter { it.isBlacklisted }.toList() }

    override fun observeWithFailCountAtLeast(threshold: Int): Flow<List<ServerCheckStatsEntity>> =
        state.map { it.values.filter { it.failCount >= threshold }.toList() }

    override fun observeAll(): Flow<List<ServerCheckStatsEntity>> =
        state.map { it.values.toList() }

    override suspend fun recordCheck(
        serverId: Long,
        passed: Boolean,
        now: Long,
        failThreshold: Int,
    ) {
        val existing = state.value[serverId]
        val nextCheckCount = (existing?.checkCount ?: 0) + 1
        val nextFailCount = if (passed) 0 else (existing?.failCount ?: 0) + 1
        val nextBlacklisted = nextFailCount >= failThreshold
        state.value = state.value + (serverId to ServerCheckStatsEntity(
            serverId = serverId,
            checkCount = nextCheckCount,
            failCount = nextFailCount,
            lastCheckAt = now,
            isBlacklisted = nextBlacklisted,
            blacklistReason = when {
                passed -> null
                !passed && nextBlacklisted -> "fail_count_reached_$failThreshold"
                else -> existing?.blacklistReason
            },
        ))
    }

    override suspend fun unblacklist(serverId: Long) {
        state.value[serverId]?.let { existing ->
            state.value = state.value + (serverId to existing.copy(isBlacklisted = false, blacklistReason = null))
        }
    }

    override suspend fun resetStats(serverId: Long) {
        state.value = state.value - serverId
    }
}
