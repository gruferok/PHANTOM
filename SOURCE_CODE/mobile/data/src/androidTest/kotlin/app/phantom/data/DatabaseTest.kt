package app.phantom.data

import android.content.Context
import android.database.sqlite.SQLiteConstraintException
import androidx.room.Room
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.data.entity.CheckResultEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.data.entity.SubscriptionEntity
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.test.runTest
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class DatabaseTest {
    private lateinit var db: PhantomDatabase

    @Before
    fun setUp() {
        val context = ApplicationProvider.getApplicationContext<Context>()
        db = Room.inMemoryDatabaseBuilder(context, PhantomDatabase::class.java).build()
    }

    @After
    fun tearDown() {
        db.close()
    }

    private fun server(subscriptionId: Long?, key: String, fromRules: Boolean = false) = ServerEntity(
        subscriptionId = subscriptionId,
        name = "s",
        link = "vless://x",
        spec = ServerSpec(protocol = "vless", name = "s", address = "1.2.3.4", port = 443, core = CoreKind.SINGBOX),
        identityKey = key,
        fromRules = fromRules,
    )

    @Test
    fun uniqueIdentityKeyPerSubscription() = runTest {
        val subId = db.subscriptions().insert(SubscriptionEntity(name = "a", url = "https://a", identityId = null))
        db.servers().insert(server(subId, key = "k1"))
        assertThrows(SQLiteConstraintException::class.java) { runBlocking { db.servers().insert(server(subId, key = "k1")) } }
    }

    @Test
    fun deletingSubscriptionDeletesItsServersAndResults() = runTest {
        val subId = db.subscriptions().insert(SubscriptionEntity(name = "a", url = "https://a", identityId = null))
        val serverId = db.servers().insert(server(subId, key = "k1"))
        val checkId = db.serviceChecks().insert(ServiceCheckEntity(name = "c1", url = "https://c"))
        db.checkResults().upsert(CheckResultEntity(serverId = serverId, checkId = checkId, verdict = "ok", matchedRule = "", status = 200, at = 0))

        db.subscriptions().deleteById(subId)

        assertTrue(db.servers().getForSubscription(subId).isEmpty())
        assertTrue(db.checkResults().getForServer(serverId).isEmpty())
    }

    @Test
    fun serverFromRulesSurvivesWithoutSubscription() = runTest {
        val id = db.servers().insert(server(null, key = "k2", fromRules = true))

        val loaded = db.servers().getById(id)

        assertEquals(true, loaded?.fromRules)
        assertNull(loaded?.subscriptionId)
    }

    @Test
    fun applyMergeDeletesManyServersInOneCall() = runTest {
        val subId = db.subscriptions().insert(SubscriptionEntity(name = "a", url = "https://a", identityId = null))
        val ids = (1..1500).map { i -> db.servers().insert(server(subId, key = "k$i")) }

        db.servers().applyMerge(upserts = emptyList(), removedIds = ids)

        assertTrue(db.servers().getForSubscription(subId).isEmpty())
    }

    @Test
    fun applyMergeUpdatesExistingServerKeepsCheckResults() = runTest {
        val subId = db.subscriptions().insert(SubscriptionEntity(name = "a", url = "https://a", identityId = null))
        val serverId = db.servers().insert(server(subId, key = "k1"))
        val checkId = db.serviceChecks().insert(ServiceCheckEntity(name = "c1", url = "https://c"))
        db.checkResults().upsert(CheckResultEntity(serverId = serverId, checkId = checkId, verdict = "ok", matchedRule = "", status = 200, at = 0))

        val renamed = server(subId, key = "k1").copy(id = serverId, name = "renamed")
        db.servers().applyMerge(upserts = listOf(renamed), removedIds = emptyList())

        assertEquals("renamed", db.servers().getById(serverId)?.name)
        assertTrue(db.checkResults().getForServer(serverId).isNotEmpty())
    }
}
