package app.phantom.data.repo

import androidx.room.withTransaction
import app.phantom.data.PhantomDatabase

/**
 * Runs a block as one atomic database transaction. A Room `@Transaction` DAO method (like
 * [ServerDao.applyMerge]) only covers writes through one DAO; this covers a caller that writes
 * through several repos at once (e.g. `BundleImporter.apply`, spec 9.1/task 13) and needs all of
 * it to commit — or none of it — together.
 */
interface TransactionRunner {
    suspend fun <T> run(block: suspend () -> T): T
}

class RoomTransactionRunner(private val db: PhantomDatabase) : TransactionRunner {
    override suspend fun <T> run(block: suspend () -> T): T = db.withTransaction { block() }
}
