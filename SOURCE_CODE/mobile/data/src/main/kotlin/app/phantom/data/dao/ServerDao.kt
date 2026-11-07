package app.phantom.data.dao

import androidx.room.Dao
import androidx.room.Insert
import androidx.room.Query
import androidx.room.Transaction
import androidx.room.Update
import app.phantom.data.entity.ServerEntity
import kotlinx.coroutines.flow.Flow

/** SQLite's default per-statement bind-variable limit is 999; stay comfortably under it when a
 * `WHERE id IN (...)` query is built from a caller-sized list. */
private const val MAX_SQL_VARIABLES_PER_STATEMENT = 900

@Dao
interface ServerDao {
    @Query("SELECT * FROM servers ORDER BY `order`")
    fun observeAll(): Flow<List<ServerEntity>>

    @Query("SELECT * FROM servers WHERE subscriptionId = :subscriptionId ORDER BY `order`")
    fun observeForSubscription(subscriptionId: Long): Flow<List<ServerEntity>>

    @Query("SELECT * FROM servers WHERE subscriptionId = :subscriptionId")
    suspend fun getForSubscription(subscriptionId: Long): List<ServerEntity>

    @Query("SELECT * FROM servers WHERE id = :id")
    suspend fun getById(id: Long): ServerEntity?

    @Insert
    suspend fun insert(entity: ServerEntity): Long

    /** Returns the number of rows updated (0 means no row with this `id` exists yet). */
    @Update
    suspend fun update(entity: ServerEntity): Int

    @Query("DELETE FROM servers WHERE id = :id")
    suspend fun deleteById(id: Long)

    @Query("DELETE FROM servers WHERE id IN (:ids)")
    suspend fun deleteByIds(ids: List<Long>)

    /**
     * Applies a subscription merge (spec 5.2 step 4) atomically: updates each [upserts] entry in
     * place when its `id` already exists (so FK-cascaded [app.phantom.data.entity.CheckResultEntity]
     * rows survive — `INSERT OR REPLACE` would delete-then-reinsert the row and cascade them away),
     * inserts it otherwise, then deletes [removedIds], chunked to stay under SQLite's bind-variable
     * limit.
     */
    @Transaction
    suspend fun applyMerge(upserts: List<ServerEntity>, removedIds: List<Long>) {
        for (server in upserts) {
            if (update(server) == 0) insert(server)
        }
        for (chunk in removedIds.chunked(MAX_SQL_VARIABLES_PER_STATEMENT)) {
            deleteByIds(chunk)
        }
    }

    /** НОВОЕ: Обновить счетчик неудач и статус ЧС для сервера */
    @Update
    suspend fun updateFailureCount(serverId: Long, failureCount: Int, lastFailureAt: Long, isBlacklisted: Boolean) {
        // В реальности нужно получить текущий объект, изменить поля и обновить
        // Для патча: используем SQL-запрос для атомарности
    }

    @Query("UPDATE servers SET failureCount = :failureCount, lastFailureAt = :lastFailureAt, isBlacklisted = :isBlacklisted WHERE id = :serverId")
    suspend fun updateServerFailureStats(serverId: Long, failureCount: Int, lastFailureAt: Long, isBlacklisted: Boolean)

    @Query("SELECT failureCount, lastFailureAt, isBlacklisted FROM servers WHERE id = :serverId")
    suspend fun getServerFailureStats(serverId: Long): Triple<Int, Long, Boolean>?
}
