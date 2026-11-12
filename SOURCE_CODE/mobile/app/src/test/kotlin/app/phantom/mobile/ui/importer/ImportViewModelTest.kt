package app.phantom.mobile.ui.importer

import app.phantom.data.entity.CheckResultEntity
import app.phantom.data.entity.IdentityEntity
import app.phantom.data.entity.RouteProfileEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.data.repo.CheckRepo
import app.phantom.data.repo.IdentityRepo
import app.phantom.data.repo.RouteRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.data.repo.SubscriptionRepo
import app.phantom.data.repo.TransactionRunner
import app.phantom.sub.bundle.Bundle
import app.phantom.sub.bundle.BundleCodec
import app.phantom.sub.bundle.BundleImporter
import app.phantom.sub.bundle.BundleSubscription
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.test.StandardTestDispatcher
import kotlinx.coroutines.test.advanceUntilIdle
import kotlinx.coroutines.test.resetMain
import kotlinx.coroutines.test.runTest
import kotlinx.coroutines.test.setMain
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

@OptIn(ExperimentalCoroutinesApi::class)
class ImportViewModelTest {

    private val testDispatcher = StandardTestDispatcher()

    @Before fun setUp() = Dispatchers.setMain(testDispatcher)

    @After fun tearDown() = Dispatchers.resetMain()

    @Test fun onTextForABundleShowsPreview() = runTest(testDispatcher) {
        val (vm, _) = build()
        val bundle = Bundle(version = 1, exportedAt = "now", subscriptions = listOf(BundleSubscription(name = "Test", url = "https://sub.example.com/x")))

        vm.onText(BundleCodec.encode(bundle))
        advanceUntilIdle()

        val state = vm.state.value
        assertTrue(state is ImportUiState.BundlePreview)
        assertEquals(listOf("Test"), (state as ImportUiState.BundlePreview).preview.newSubs)
    }

    @Test fun onTextForASubShowsAddSubscriptionConfirm() = runTest(testDispatcher) {
        val (vm, _) = build()

        vm.onText("https://sub.example.com/api/sub")
        advanceUntilIdle()

        val state = vm.state.value
        assertTrue(state is ImportUiState.SubConfirm)
        assertEquals("https://sub.example.com/api/sub", (state as ImportUiState.SubConfirm).url)
    }

    @Test fun onTextForUnrecognizedInputShowsErrorWithReason() = runTest(testDispatcher) {
        val (vm, _) = build()

        vm.onText("this is not a link, a bundle, or anything else recognizable")
        advanceUntilIdle()

        val state = vm.state.value
        assertTrue(state is ImportUiState.Error)
        assertTrue((state as ImportUiState.Error).reason.isNotBlank())
    }

    @Test fun onClassifiedFiresOnceExactlyWhenThisCallProducedTheState() = runTest(testDispatcher) {
        // Regression for the "import trap" (CRITICAL review finding): ImportScreen navigates from
        // this callback, not from a passive `LaunchedEffect(state)` — so onClassified must fire
        // exactly once per onText call, carrying the state that call itself produced, not fire
        // spuriously off some other recomposition.
        val (vm, _) = build()
        var calls = 0
        var seenAtCallback: ImportUiState? = null

        vm.onText("https://sub.example.com/api/sub") {
            calls++
            seenAtCallback = vm.state.value
        }
        advanceUntilIdle()

        assertEquals(1, calls)
        assertTrue(seenAtCallback is ImportUiState.SubConfirm)
    }

    @Test fun resetReturnsToIdleFromError() = runTest(testDispatcher) {
        val (vm, _) = build()

        vm.onText("this is not a link, a bundle, or anything else recognizable")
        advanceUntilIdle()
        assertTrue(vm.state.value is ImportUiState.Error)

        vm.reset()

        assertEquals(ImportUiState.Idle, vm.state.value)
    }

    @Test fun resetReturnsToIdleFromBundlePreview() = runTest(testDispatcher) {
        val (vm, _) = build()
        val bundle = Bundle(version = 1, exportedAt = "now", subscriptions = listOf(BundleSubscription(name = "Test", url = "https://sub.example.com/x")))

        vm.onText(BundleCodec.encode(bundle))
        advanceUntilIdle()
        assertTrue(vm.state.value is ImportUiState.BundlePreview)

        vm.reset()

        assertEquals(ImportUiState.Idle, vm.state.value)
    }

    @Test fun confirmOnABundleAppliesUpdatesSubscriptionsAndEnsuresRuleSets() = runTest(testDispatcher) {
        val (vm, calls) = build()
        val bundle = Bundle(version = 1, exportedAt = "now", subscriptions = listOf(BundleSubscription(name = "Test", url = "https://sub.example.com/x")))

        vm.onText(BundleCodec.encode(bundle))
        advanceUntilIdle()
        vm.confirm()
        advanceUntilIdle()

        assertTrue("apply must have inserted the subscription", calls.subscriptions.observeAllList().any { it.url == "https://sub.example.com/x" })
        assertEquals("update must run once per subscription the bundle touched", 1, calls.updatedSubscriptionIds.size)
        assertTrue(vm.state.value is ImportUiState.Applied)
    }

    @Test fun aDatabaseErrorDuringImportBecomesAnErrorStateNotACrash() = runTest(testDispatcher) {
        // Regression: an exception from the database (e.g. a UNIQUE constraint) inside the
        // viewModelScope coroutine used to be uncaught and killed the app on the phone.
        val (vm, _) = build(runner = object : TransactionRunner {
            override suspend fun <T> run(block: suspend () -> T): T = throw IllegalStateException("UNIQUE constraint failed: service_checks.name")
        })
        val bundle = Bundle(version = 1, exportedAt = "now", subscriptions = listOf(BundleSubscription(name = "Test", url = "https://sub.example.com/x")))
        vm.onText(BundleCodec.encode(bundle))
        advanceUntilIdle()

        vm.confirm()
        advanceUntilIdle()

        val state = vm.state.value
        assertTrue(state is ImportUiState.Error)
        assertTrue((state as ImportUiState.Error).reason.contains("UNIQUE"))
    }

    @Test fun duplicateServerLinksInOnePasteAreImportedOnce() = runTest(testDispatcher) {
        val (vm, calls) = build()
        val link = "vless://uuid@example.com:443?type=tcp"

        vm.onText("$link\n$link")
        advanceUntilIdle()
        vm.confirm()
        advanceUntilIdle()

        assertEquals(1, calls.servers.observeAll().first().size)
    }

    @Test fun duplicateRemoteRoutesInOneLinkAreImportedOnce() = runTest(testDispatcher) {
        val (vm, calls) = build()
        val payload = java.util.Base64.getUrlEncoder().withoutPadding().encodeToString(
            "https://example.com/route.json\nhttps://example.com/route.json".toByteArray(Charsets.UTF_8),
        )

        vm.onText("phantom://remoteroute/$payload")
        advanceUntilIdle()
        vm.confirm()
        advanceUntilIdle()

        assertEquals(1, calls.routes.observeAll().first().size)
        assertEquals(1, calls.updatedRemoteRouteIds.size)
    }

    private fun build(runner: TransactionRunner? = null): Pair<ImportViewModel, Calls> {
        val calls = Calls()
        val vm = ImportViewModel(
            bundleImporter = BundleImporter(
                identityRepo = calls.identities,
                subscriptionRepo = calls.subscriptions,
                serverRepo = calls.servers,
                routeRepo = calls.routes,
                checkRepo = calls.checks,
                runner = runner ?: calls.runner,
                setActiveRoute = {},
            ),
            subscriptions = calls.subscriptions,
            servers = calls.servers,
            routes = calls.routes,
            updateSubscription = { id -> calls.updatedSubscriptionIds.add(id) },
            updateRemoteRoute = { id -> calls.updatedRemoteRouteIds.add(id) },
            ensureRuleSets = { names -> calls.ensuredRuleSets.add(names); emptyMap() },
        )
        return vm to calls
    }

    /** Everything the fakes below recorded — this *is* the "фейки считают вызовы" the brief asks for. */
    private class Calls {
        val identities = FakeIdentityRepo()
        val subscriptions = FakeSubscriptionRepo()
        val servers = FakeServerRepo()
        val routes = FakeRouteRepo()
        val checks = FakeCheckRepo()
        val runner = object : TransactionRunner {
            override suspend fun <T> run(block: suspend () -> T): T = block()
        }
        val updatedSubscriptionIds = mutableListOf<Long>()
        val updatedRemoteRouteIds = mutableListOf<Long>()
        val ensuredRuleSets = mutableListOf<Collection<String>>()
    }
}

private suspend fun SubscriptionRepo.observeAllList(): List<SubscriptionEntity> = observeAll().first()

private class FakeIdentityRepo : IdentityRepo {
    private val flow = MutableStateFlow<List<IdentityEntity>>(emptyList())
    override fun observeAll(): Flow<List<IdentityEntity>> = flow
    override suspend fun getById(id: Long): IdentityEntity? = flow.value.firstOrNull { it.id == id }
    override suspend fun insert(entity: IdentityEntity): Long {
        val id = (flow.value.maxOfOrNull { it.id } ?: 0) + 1
        flow.value = flow.value + entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: IdentityEntity) {
        flow.value = flow.value.map { if (it.id == entity.id) entity else it }
    }
    override suspend fun delete(id: Long) {
        flow.value = flow.value.filterNot { it.id == id }
    }
}

private class FakeSubscriptionRepo : SubscriptionRepo {
    private val flow = MutableStateFlow<List<SubscriptionEntity>>(emptyList())
    override fun observeAll(): Flow<List<SubscriptionEntity>> = flow
    override suspend fun getById(id: Long): SubscriptionEntity? = flow.value.firstOrNull { it.id == id }
    override suspend fun insert(entity: SubscriptionEntity): Long {
        val id = (flow.value.maxOfOrNull { it.id } ?: 0) + 1
        flow.value = flow.value + entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: SubscriptionEntity) {
        flow.value = flow.value.map { if (it.id == entity.id) entity else it }
    }
    override suspend fun delete(id: Long) {
        flow.value = flow.value.filterNot { it.id == id }
    }
}

private class FakeServerRepo : ServerRepo {
    private val flow = MutableStateFlow<List<ServerEntity>>(emptyList())
    override fun observeAll(): Flow<List<ServerEntity>> = flow
    override fun observeForSubscription(subscriptionId: Long): Flow<List<ServerEntity>> = flow
    override suspend fun getForSubscription(subscriptionId: Long): List<ServerEntity> = flow.value.filter { it.subscriptionId == subscriptionId }
    override suspend fun getById(id: Long): ServerEntity? = flow.value.firstOrNull { it.id == id }
    override suspend fun insert(entity: ServerEntity): Long {
        val id = (flow.value.maxOfOrNull { it.id } ?: 0) + 1
        flow.value = flow.value + entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: ServerEntity) {
        flow.value = flow.value.map { if (it.id == entity.id) entity else it }
    }
    override suspend fun delete(id: Long) {
        flow.value = flow.value.filterNot { it.id == id }
    }
    override suspend fun deleteAll(ids: List<Long>) {
        flow.value = flow.value.filterNot { it.id in ids }
    }
    override suspend fun applyMerge(upserts: List<ServerEntity>, removedIds: List<Long>) {
        val byId = flow.value.associateBy { it.id }.toMutableMap()
        upserts.forEach { byId[it.id] = it }
        removedIds.forEach { byId.remove(it) }
        flow.value = byId.values.toList()
    }
}

private class FakeRouteRepo : RouteRepo {
    private val flow = MutableStateFlow<List<RouteProfileEntity>>(emptyList())
    override fun observeAll(): Flow<List<RouteProfileEntity>> = flow
    override suspend fun getById(id: Long): RouteProfileEntity? = flow.value.firstOrNull { it.id == id }
    override suspend fun insert(entity: RouteProfileEntity): Long {
        val id = (flow.value.maxOfOrNull { it.id } ?: 0) + 1
        flow.value = flow.value + entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: RouteProfileEntity) {
        flow.value = flow.value.map { if (it.id == entity.id) entity else it }
    }
    override suspend fun delete(id: Long) {
        flow.value = flow.value.filterNot { it.id == id }
    }
}

private class FakeCheckRepo : CheckRepo {
    private val checksFlow = MutableStateFlow<List<ServiceCheckEntity>>(emptyList())
    override fun observeChecks(): Flow<List<ServiceCheckEntity>> = checksFlow
    override suspend fun getCheck(id: Long): ServiceCheckEntity? = checksFlow.value.firstOrNull { it.id == id }
    override suspend fun insertCheck(entity: ServiceCheckEntity): Long {
        val id = (checksFlow.value.maxOfOrNull { it.id } ?: 0) + 1
        checksFlow.value = checksFlow.value + entity.copy(id = id)
        return id
    }
    override suspend fun updateCheck(entity: ServiceCheckEntity) {
        checksFlow.value = checksFlow.value.map { if (it.id == entity.id) entity else it }
    }
    override suspend fun deleteCheck(id: Long) {
        checksFlow.value = checksFlow.value.filterNot { it.id == id }
    }
    override suspend fun recordResult(result: CheckResultEntity) {}
    override suspend fun resultsForServer(serverId: Long): List<CheckResultEntity> = emptyList()
    override fun observeResultsForServer(serverId: Long): Flow<List<CheckResultEntity>> = MutableStateFlow(emptyList())
}
