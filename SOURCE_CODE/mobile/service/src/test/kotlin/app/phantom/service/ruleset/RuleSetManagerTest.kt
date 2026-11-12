package app.phantom.service.ruleset

import app.phantom.data.dao.RuleSetFileDao
import app.phantom.data.entity.RuleSetFileEntity
import java.io.File
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.test.runTest
import okhttp3.OkHttpClient
import okhttp3.mockwebserver.MockResponse
import okhttp3.mockwebserver.MockWebServer
import okhttp3.mockwebserver.SocketPolicy
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/**
 * `RuleSetCatalog` (`:config`) maps real names to real GitHub URLs from its generated resource,
 * and [RuleSetManager] talks to that singleton directly (nothing to fake it with, by design — see
 * the class doc). So instead of a fake catalogue, every client built here rewrites the outgoing
 * request onto [server]'s own URL via an interceptor: the *name* passed to `ensure` is a real one
 * (`geoip-ru`), the network call itself never leaves localhost.
 */
class RuleSetManagerTest {
    @get:Rule val tmp = TemporaryFolder()

    private lateinit var server: MockWebServer

    /** Present in `mobile/config/src/main/resources/srslist.json`. */
    private val realName = "geoip-ru"

    @Before fun setUp() {
        server = MockWebServer()
        server.start()
    }

    @After fun tearDown() {
        server.shutdown()
    }

    private fun redirectingClient(target: MockWebServer) = OkHttpClient.Builder()
        .addInterceptor { chain -> chain.proceed(chain.request().newBuilder().url(target.url("/rs")).build()) }
        .build()

    /** A client whose every request fails to connect at all — the "wrong port" direct client. */
    private fun unreachableClient() = OkHttpClient.Builder()
        .addInterceptor { chain -> chain.proceed(chain.request().newBuilder().url("http://127.0.0.1:1/rs").build()) }
        .build()

    @Test fun downloadsAndReturnsPath() = runTest {
        server.enqueue(MockResponse().setBody("srs-bytes"))
        val dao = FakeRuleSetFileDao()
        val manager = RuleSetManager(tmp.root, dao, redirectingClient(server)) { null }

        val result = manager.ensure(listOf(realName))

        val path = result[realName]
        assertNotNull(path)
        assertTrue(File(path!!).exists())
        assertEquals("srs-bytes", File(path).readText())
        assertEquals(path, dao.byName[realName]?.localPath)
        assertNull(dao.byName[realName]?.lastError)
    }

    @Test fun directFailureRetriesViaProxy() = runTest {
        server.enqueue(MockResponse().setBody("via-proxy-bytes"))
        val dao = FakeRuleSetFileDao()
        val manager = RuleSetManager(tmp.root, dao, unreachableClient()) { redirectingClient(server) }

        val result = manager.ensure(listOf(realName))

        val path = result[realName]
        assertNotNull(path)
        assertEquals("via-proxy-bytes", File(path!!).readText())
    }

    @Test fun failureKeepsOldFileAndRecordsError() = runTest {
        val oldFile = tmp.newFile("$realName.srs")
        oldFile.writeText("old-bytes")
        val dao = FakeRuleSetFileDao(
            mutableMapOf(realName to RuleSetFileEntity(name = realName, url = "https://old", localPath = oldFile.absolutePath, downloadedAt = 111L)),
        )
        server.enqueue(MockResponse().setResponseCode(500))
        val manager = RuleSetManager(tmp.root, dao, redirectingClient(server)) { null }

        val result = manager.ensure(listOf(realName))

        assertTrue(realName !in result)
        assertEquals("old-bytes", oldFile.readText())
        assertEquals(oldFile.absolutePath, dao.byName[realName]?.localPath)
        assertNotNull(dao.byName[realName]?.lastError)
    }

    @Test fun oversizedDownloadDoesNotReplaceOldFile() = runTest {
        val oldFile = tmp.newFile("$realName.srs")
        oldFile.writeText("old-bytes")
        val dao = FakeRuleSetFileDao(
            mutableMapOf(realName to RuleSetFileEntity(name = realName, url = "https://old", localPath = oldFile.absolutePath, downloadedAt = 111L)),
        )
        server.enqueue(MockResponse().setBody("123456789").removeHeader("Content-Length"))
        val manager = RuleSetManager(tmp.root, dao, redirectingClient(server), { null }, maxResponseBytes = 8)

        val result = manager.ensure(listOf(realName))

        assertTrue(result.isEmpty())
        assertEquals("old-bytes", oldFile.readText())
        assertNotNull(dao.byName[realName]?.lastError)
        assertTrue(tmp.root.listFiles().orEmpty().none { it.name.endsWith(".tmp") })
    }

    @Test fun unknownNameIsSkipped() = runTest {
        val dao = FakeRuleSetFileDao()
        val manager = RuleSetManager(tmp.root, dao, redirectingClient(server)) { null }

        val result = manager.ensure(listOf("definitely-not-a-real-rule-set-xyz"))

        assertTrue(result.isEmpty())
        assertTrue(dao.byName.isEmpty())
        assertEquals(0, server.requestCount)
    }

    @Test fun partialDownloadDoesNotReplaceFile() = runTest {
        val oldFile = tmp.newFile("$realName.srs")
        oldFile.writeText("old-bytes")
        val dao = FakeRuleSetFileDao(
            mutableMapOf(realName to RuleSetFileEntity(name = realName, url = "https://old", localPath = oldFile.absolutePath, downloadedAt = 111L)),
        )
        server.enqueue(
            MockResponse()
                .setBody("this body never arrives in full, honest")
                .setSocketPolicy(SocketPolicy.DISCONNECT_DURING_RESPONSE_BODY),
        )
        val manager = RuleSetManager(tmp.root, dao, redirectingClient(server)) { null }

        val result = manager.ensure(listOf(realName))

        assertTrue(realName !in result)
        assertEquals("old-bytes", oldFile.readText())
        assertFalse(File(tmp.root, "$realName.srs.tmp").exists())
    }
}

private class FakeRuleSetFileDao(val byName: MutableMap<String, RuleSetFileEntity> = mutableMapOf()) : RuleSetFileDao {
    override fun observeAll(): Flow<List<RuleSetFileEntity>> = MutableStateFlow(byName.values.toList())
    override suspend fun getByName(name: String): RuleSetFileEntity? = byName[name]
    override suspend fun upsert(entity: RuleSetFileEntity) { byName[entity.name] = entity }
    override suspend fun deleteByName(name: String) { byName.remove(name) }
}
