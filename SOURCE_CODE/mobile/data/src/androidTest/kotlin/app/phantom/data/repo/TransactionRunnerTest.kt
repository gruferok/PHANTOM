package app.phantom.data.repo

import android.content.Context
import android.database.sqlite.SQLiteConstraintException
import androidx.room.Room
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import app.phantom.data.PhantomDatabase
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.data.entity.SubscriptionEntity
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.test.runTest
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith

/**
 * [RoomTransactionRunner] against a real in-memory Room database (this module already has the
 * androidTest infrastructure `DatabaseTest` uses — no Robolectric/new source set needed). This is
 * what `BundleImporter.apply` (`:sub`, task 13) relies on for "a bundle either lands in full or
 * not at all": a failure partway through one `run { }` call — here, a second write through a
 * *different* DAO than the first — must roll back everything the block already wrote, not just
 * that DAO's own write.
 */
@RunWith(AndroidJUnit4::class)
class TransactionRunnerTest {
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

    @Test
    fun failurePartwayThroughRollsBackEveryDaoWriteInTheBlock() = runTest {
        val runner = RoomTransactionRunner(db)
        // service_checks has a unique index on `name` — inserting one with a name that's already
        // taken is the failure that (in BundleImporter) would come from a later apply* step, e.g.
        // applyChecks, after an earlier step (applySubscriptions) already wrote something.
        db.serviceChecks().insert(ServiceCheckEntity(name = "dup", url = "https://c"))
        var subId = -1L

        assertThrows(SQLiteConstraintException::class.java) {
            runBlocking {
                runner.run {
                    subId = db.subscriptions().insert(SubscriptionEntity(name = "a", url = "https://a", identityId = null))
                    db.serviceChecks().insert(ServiceCheckEntity(name = "dup", url = "https://other"))
                }
            }
        }

        assertNull(db.subscriptions().getById(subId))
    }

    @Test
    fun successfulBlockCommitsEveryDaoWrite() = runTest {
        val runner = RoomTransactionRunner(db)
        var subId = -1L

        runner.run {
            subId = db.subscriptions().insert(SubscriptionEntity(name = "a", url = "https://a", identityId = null))
            db.serviceChecks().insert(ServiceCheckEntity(name = "c1", url = "https://c"))
        }

        assertEquals("a", db.subscriptions().getById(subId)?.name)
    }
}
