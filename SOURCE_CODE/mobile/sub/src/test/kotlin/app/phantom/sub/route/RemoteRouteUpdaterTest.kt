package app.phantom.sub.route

import app.phantom.config.route.RouteSpec
import app.phantom.config.route.RuleSpec
import app.phantom.data.entity.RouteProfileEntity
import app.phantom.data.repo.RouteRepo
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.test.runTest
import okhttp3.OkHttpClient
import okhttp3.mockwebserver.MockResponse
import okhttp3.mockwebserver.MockWebServer
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class RemoteRouteUpdaterTest {
    private lateinit var server: MockWebServer

    @Before fun setUp() {
        server = MockWebServer()
        server.start()
    }

    @After fun tearDown() {
        server.shutdown()
    }

    private fun oldProfile(remoteUrl: String) = RouteProfileEntity(
        id = 1,
        name = "Old name",
        route = RouteSpec(rules = listOf(RuleSpec(name = "old rule", outbound = "direct")), final = "proxy"),
        remoteUrl = remoteUrl,
        autoUpdate = true,
    )

    @Test fun jsonProfileReplacesRules() = runTest {
        server.enqueue(
            MockResponse().setBody(
                """{"kind":"throne-route-profile","v":1,"name":"Remote","default_outbound":"direct","rules":[""" +
                    """{"name":"a","domain":["a.com"],"action":"route","outbound":"proxy"},""" +
                    """{"name":"b","ip_is_private":true,"action":"route","outbound":"direct"}]}""",
            ),
        )
        val repo = FakeRouteRepo(mutableMapOf(1L to oldProfile(server.url("/route").toString())))
        val updater = RemoteRouteUpdater(OkHttpClient(), repo)

        val result = updater.update(1)

        assertTrue(result.isSuccess)
        assertEquals(2, result.getOrThrow())
        val updated = repo.byId.getValue(1)
        assertEquals(2, updated.route.rules.size)
        assertEquals("direct", updated.route.final)
        assertEquals("Old name", updated.name) // a name the user already set survives the update
    }

    @Test fun adoptsRemoteNameWhenProfileHasNone() = runTest {
        server.enqueue(
            MockResponse().setBody(
                """{"kind":"throne-route-profile","v":1,"name":"Remote Name","default_outbound":"proxy","rules":[""" +
                    """{"name":"a","domain":["a.com"],"action":"route","outbound":"proxy"}]}""",
            ),
        )
        val old = oldProfile(server.url("/route").toString()).copy(name = "")
        val repo = FakeRouteRepo(mutableMapOf(1L to old))
        val updater = RemoteRouteUpdater(OkHttpClient(), repo)

        updater.update(1)

        assertEquals("Remote Name", repo.byId.getValue(1).name)
    }

    @Test fun downloadFailureKeepsOldRulesAndReportsFailure() = runTest {
        server.enqueue(MockResponse().setResponseCode(500))
        val old = oldProfile(server.url("/route").toString())
        val repo = FakeRouteRepo(mutableMapOf(1L to old))
        val updater = RemoteRouteUpdater(OkHttpClient(), repo)

        val result = updater.update(1)

        assertTrue(result.isFailure)
        assertEquals(old, repo.byId.getValue(1))
    }

    @Test fun processRulesGoToSkipped() = runTest {
        server.enqueue(
            MockResponse().setBody(
                """{"kind":"throne-route-profile","v":1,"name":"Remote","default_outbound":"proxy","rules":[""" +
                    """{"name":"vr","process_path_regex":["(?i)^J:/vr2/.*"],"action":"route","outbound":"direct"},""" +
                    """{"name":"keep","domain":["a.com"],"action":"route","outbound":"proxy"}]}""",
            ),
        )
        val repo = FakeRouteRepo(mutableMapOf(1L to oldProfile(server.url("/route").toString())))
        val updater = RemoteRouteUpdater(OkHttpClient(), repo)

        val result = updater.update(1)

        assertTrue(result.isSuccess)
        assertEquals(1, result.getOrThrow())
        val updated = repo.byId.getValue(1)
        assertEquals(1, updated.route.rules.size)
        assertEquals(1, updated.skipped.size)
        assertTrue(updated.skipped[0].contains("process_path_regex"))
    }

    @Test fun oversizedDownloadKeepsOldRules() = runTest {
        server.enqueue(MockResponse().setBody("123456789").removeHeader("Content-Length"))
        val old = oldProfile(server.url("/route").toString())
        val repo = FakeRouteRepo(mutableMapOf(1L to old))
        val updater = RemoteRouteUpdater(OkHttpClient(), repo, maxBodyBytes = 8)

        val result = updater.update(1)

        assertTrue(result.isFailure)
        assertEquals(old, repo.byId[1])
    }

    @Test fun noRemoteUrlFails() = runTest {
        val repo = FakeRouteRepo(mutableMapOf(1L to oldProfile("")))
        val updater = RemoteRouteUpdater(OkHttpClient(), repo)

        assertTrue(updater.update(1).isFailure)
    }
}

private class FakeRouteRepo(val byId: MutableMap<Long, RouteProfileEntity>) : RouteRepo {
    override fun observeAll(): Flow<List<RouteProfileEntity>> = MutableStateFlow(byId.values.toList())
    override suspend fun getById(id: Long): RouteProfileEntity? = byId[id]
    override suspend fun insert(entity: RouteProfileEntity): Long {
        val id = (byId.keys.maxOrNull() ?: 0) + 1
        byId[id] = entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: RouteProfileEntity) { byId[entity.id] = entity }
    override suspend fun delete(id: Long) { byId.remove(id) }
}
