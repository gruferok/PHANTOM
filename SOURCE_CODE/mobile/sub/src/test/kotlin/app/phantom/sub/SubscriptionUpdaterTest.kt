package app.phantom.sub

import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.data.entity.IdentityEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.data.repo.IdentityRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.data.repo.SubscriptionRepo
import app.phantom.sub.fetch.SubscriptionFetcher
import app.phantom.sub.identity.DeviceDefaults
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.test.runTest
import okhttp3.OkHttpClient
import okhttp3.mockwebserver.MockResponse
import okhttp3.mockwebserver.MockWebServer
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/** Covers `SubscriptionUpdater.update`, with fake in-memory repos so no Room/Android is needed. */
class SubscriptionUpdaterTest {
    private lateinit var server: MockWebServer

    @Before fun setUp() {
        server = MockWebServer()
        server.start()
    }

    @After fun tearDown() {
        server.shutdown()
    }

    private fun device() = DeviceDefaults("UA", "hwid", "Android", "Android 12", "model")

    private fun oldServer() = ServerEntity(
        id = 1,
        subscriptionId = 1,
        name = "old",
        link = "",
        spec = ServerSpec(protocol = "vless", name = "old", address = "1.1.1.1", port = 443, core = CoreKind.SINGBOX),
        identityKey = "k1",
    )

    @Test fun failedFetchKeepsOldServers() = runTest {
        server.enqueue(MockResponse().setResponseCode(500))

        val subscription = SubscriptionEntity(id = 1, name = "s", url = server.url("/sub").toString(), identityId = null)
        val subscriptionRepo = FakeSubscriptionRepo(mutableMapOf(1L to subscription))
        val serverRepo = FakeServerRepo(mutableMapOf(1L to oldServer()))
        val updater = SubscriptionUpdater(subscriptionRepo, serverRepo, FakeIdentityRepo(mutableMapOf()), SubscriptionFetcher(OkHttpClient()), device())

        val result = updater.update(1)

        assertTrue(result.isFailure)
        assertEquals(1, serverRepo.byId.size)
        assertEquals("old", serverRepo.byId[1]?.name)
        assertNotNull(subscriptionRepo.byId[1]?.lastUpdateError)
    }

    @Test fun nothingParsedIsAnErrorNotSuccess() = runTest {
        // A JSON core config, not a link list: every "line" fails to parse (no scheme), so
        // nothing at all comes back as ParseResult.Ok.
        server.enqueue(MockResponse().setBody("""{"outbounds": []}"""))

        val subscription = SubscriptionEntity(id = 1, name = "s", url = server.url("/sub").toString(), identityId = null)
        val subscriptionRepo = FakeSubscriptionRepo(mutableMapOf(1L to subscription))
        val serverRepo = FakeServerRepo(mutableMapOf(1L to oldServer()))
        val updater = SubscriptionUpdater(subscriptionRepo, serverRepo, FakeIdentityRepo(mutableMapOf()), SubscriptionFetcher(OkHttpClient()), device())

        val result = updater.update(1)

        assertTrue(result.isFailure)
        assertEquals(1, serverRepo.byId.size)
        assertEquals("old", serverRepo.byId[1]?.name)
        assertEquals("формат не поддержан", subscriptionRepo.byId[1]?.lastUpdateError)
        assertEquals(1, subscriptionRepo.byId[1]?.unparsedCount)
    }

    @Test fun malformedUrlWritesLastUpdateError() = runTest {
        val subscription = SubscriptionEntity(id = 1, name = "s", url = "not a url", identityId = null)
        val subscriptionRepo = FakeSubscriptionRepo(mutableMapOf(1L to subscription))
        val serverRepo = FakeServerRepo(mutableMapOf())
        val updater = SubscriptionUpdater(subscriptionRepo, serverRepo, FakeIdentityRepo(mutableMapOf()), SubscriptionFetcher(OkHttpClient()), device())

        val result = updater.update(1)

        assertTrue(result.isFailure)
        assertNotNull(subscriptionRepo.byId[1]?.lastUpdateError)
    }
}

private class FakeSubscriptionRepo(val byId: MutableMap<Long, SubscriptionEntity>) : SubscriptionRepo {
    override fun observeAll(): Flow<List<SubscriptionEntity>> = MutableStateFlow(byId.values.toList())
    override suspend fun getById(id: Long): SubscriptionEntity? = byId[id]
    override suspend fun insert(entity: SubscriptionEntity): Long {
        val id = (byId.keys.maxOrNull() ?: 0) + 1
        byId[id] = entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: SubscriptionEntity) { byId[entity.id] = entity }
    override suspend fun delete(id: Long) { byId.remove(id) }
}

private class FakeServerRepo(val byId: MutableMap<Long, ServerEntity>) : ServerRepo {
    override fun observeAll(): Flow<List<ServerEntity>> = MutableStateFlow(byId.values.toList())
    override fun observeForSubscription(subscriptionId: Long): Flow<List<ServerEntity>> =
        MutableStateFlow(byId.values.filter { it.subscriptionId == subscriptionId })
    override suspend fun getForSubscription(subscriptionId: Long): List<ServerEntity> =
        byId.values.filter { it.subscriptionId == subscriptionId }
    override suspend fun getById(id: Long): ServerEntity? = byId[id]
    override suspend fun insert(entity: ServerEntity): Long {
        val id = (byId.keys.maxOrNull() ?: 0) + 1
        byId[id] = entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: ServerEntity) { byId[entity.id] = entity }
    override suspend fun delete(id: Long) { byId.remove(id) }
    override suspend fun deleteAll(ids: List<Long>) { ids.forEach { byId.remove(it) } }
    override suspend fun applyMerge(upserts: List<ServerEntity>, removedIds: List<Long>) {
        for (server in upserts) {
            if (byId.containsKey(server.id)) byId[server.id] = server else insert(server)
        }
        removedIds.forEach { byId.remove(it) }
    }
}

private class FakeIdentityRepo(val byId: MutableMap<Long, IdentityEntity>) : IdentityRepo {
    override fun observeAll(): Flow<List<IdentityEntity>> = MutableStateFlow(byId.values.toList())
    override suspend fun getById(id: Long): IdentityEntity? = byId[id]
    override suspend fun insert(entity: IdentityEntity): Long {
        val id = (byId.keys.maxOrNull() ?: 0) + 1
        byId[id] = entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: IdentityEntity) { byId[entity.id] = entity }
    override suspend fun delete(id: Long) { byId.remove(id) }
}
