package app.phantom.mobile.ui.auto

import app.phantom.coreapi.ProbeOutbound
import app.phantom.data.entity.AutoModeEntity
import app.phantom.data.entity.CheckResultEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.data.repo.AutoModeRepo
import app.phantom.data.repo.CheckRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.data.repo.SubscriptionRepo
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
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/** Review finding: `importFromText` used to do nothing at all on a bad paste — no inserted mode,
 * no feedback, just silence. These cover both halves of the fix: a valid portable-format paste
 * still imports, and a bad one now surfaces a reason through [AutoViewModel.importFromText]'s
 * `onError` instead of `onImported` simply never firing. */
@OptIn(ExperimentalCoroutinesApi::class)
class AutoViewModelTest {

    private val testDispatcher = StandardTestDispatcher()

    @Before fun setUp() = Dispatchers.setMain(testDispatcher)

    @After fun tearDown() = Dispatchers.resetMain()

    @Test fun importFromTextWithValidPortableJsonInsertsAndCallsOnImported() = runTest(testDispatcher) {
        val (vm, calls) = build()
        val text = PortableAutoMode(name = "Fast RU").encode()

        var importedId: Long? = null
        var error: String? = null
        vm.importFromText(text, onImported = { importedId = it }, onError = { error = it })
        advanceUntilIdle()

        assertNull("a valid paste must not report an error", error)
        assertEquals(1L, importedId)
        assertEquals("Fast RU", calls.autoModes.getById(1L)?.mode?.name)
    }

    @Test fun importFromTextWithGarbageSurfacesParseErrorAndInsertsNothing() = runTest(testDispatcher) {
        val (vm, calls) = build()

        var imported = false
        var error: String? = null
        vm.importFromText("this is not json at all", onImported = { imported = true }, onError = { error = it })
        advanceUntilIdle()

        assertTrue("a garbage paste must not import a mode", !imported)
        assertTrue("a garbage paste must surface a non-blank reason", !error.isNullOrBlank())
        assertTrue("nothing must be inserted on a failed parse", calls.autoModes.all().isEmpty())
    }

    private fun build(): Pair<AutoViewModel, Calls> {
        val calls = Calls()
        val vm = AutoViewModel(
            autoModeId = 0L,
            autoModes = calls.autoModes,
            subscriptions = calls.subscriptions,
            checksRepo = calls.checks,
            servers = calls.servers,
            controller = CoreController(FakeCoreStarter(), io = testDispatcher) { null },
            currentAutoRuntime = { null },
        )
        return vm to calls
    }

    private class Calls {
        val autoModes = FakeAutoModeRepo()
        val subscriptions = FakeSubscriptionRepo()
        val checks = FakeCheckRepo()
        val servers = FakeServerRepo()
    }

    private class FakeCoreStarter : CoreStarter {
        override fun start(singbox: String, xray: String?): String? = null
        override fun stop() {}
        override fun swap(probe: ProbeOutbound, interrupt: Boolean): String? = null
    }
}

private class FakeAutoModeRepo : AutoModeRepo {
    private val flow = MutableStateFlow<List<AutoModeEntity>>(emptyList())
    fun all(): List<AutoModeEntity> = flow.value
    override fun observeAll(): Flow<List<AutoModeEntity>> = flow
    override suspend fun getById(id: Long): AutoModeEntity? = flow.value.firstOrNull { it.id == id }
    override suspend fun insert(entity: AutoModeEntity): Long {
        val id = (flow.value.maxOfOrNull { it.id } ?: 0) + 1
        flow.value = flow.value + entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: AutoModeEntity) {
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
