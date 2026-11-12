package app.phantom.data.dao

import androidx.room.Dao
import androidx.room.Insert
import androidx.room.OnConflictStrategy
import androidx.room.Query
import androidx.room.Transaction
import app.phantom.data.entity.FAIL_THRESHOLD_DEFAULT
import app.phantom.data.entity.ServerCheckStatsEntity
import kotlinx.coroutines.flow.Flow

@Dao
interface ServerCheckStatsDao {

    /** Статистика одного сервера. */
    @Query("SELECT * FROM server_check_stats WHERE serverId = :serverId")
    suspend fun getForServer(serverId: Long): ServerCheckStatsEntity?

    /** Поток статистики одного сервера. */
    @Query("SELECT * FROM server_check_stats WHERE serverId = :serverId")
    fun observeForServer(serverId: Long): Flow<ServerCheckStatsEntity?>

    /** Проверка, что сервер ещё существует (защита от FK-ошибки при удалении во время проверки). */
    @Query("SELECT COUNT(*) FROM servers WHERE id = :serverId")
    suspend fun serverExists(serverId: Long): Int

    /** Все серверы в ЧС (isBlacklisted = true). */
    @Query("SELECT * FROM server_check_stats WHERE isBlacklisted = 1")
    fun observeBlacklisted(): Flow<List<ServerCheckStatsEntity>>

    /** Статистика всех серверов: для фильтрации списка. */
    @Query("SELECT * FROM server_check_stats")
    fun observeAll(): Flow<List<ServerCheckStatsEntity>>

    /** Все серверы с количеством неудач >= threshold. */
    @Query("SELECT * FROM server_check_stats WHERE failCount >= :threshold")
    fun observeWithFailCountAtLeast(threshold: Int): Flow<List<ServerCheckStatsEntity>>

    /** Уpsert статистики. */
    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun upsert(entity: ServerCheckStatsEntity)

    /** Уpsert списка статистики. */
    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun upsertAll(entities: List<ServerCheckStatsEntity>)

    /** Удалить статистику сервера (при удалении сервера cascades, но можно и явно). */
    @Query("DELETE FROM server_check_stats WHERE serverId = :serverId")
    suspend fun deleteForServer(serverId: Long)

    /**
     * Атомарно обновить статистику после одной проверки:
     * - checkCount += 1
     * - lastCheckAt = now
     * - при неудаче: failCount += 1, при успехе: failCount = 0, isBlacklisted = false
     * - при failCount >= threshold: isBlacklisted = true
     */
    @Transaction
    suspend fun recordCheck(
        serverId: Long,
        passed: Boolean,
        now: Long,
        failThreshold: Int = FAIL_THRESHOLD_DEFAULT,
    ) {
        if (serverExists(serverId) == 0) return
        val existing = getForServer(serverId)
        val nextCheckCount = (existing?.checkCount ?: 0) + 1
        val nextFailCount = if (passed) 0 else (existing?.failCount ?: 0) + 1
        val nextBlacklisted = nextFailCount >= failThreshold
        val reason = when {
            passed -> null
            !passed && nextBlacklisted -> "fail_count_reached_$failThreshold"
            else -> existing?.blacklistReason
        }

        upsert(
            ServerCheckStatsEntity(
                serverId = serverId,
                checkCount = nextCheckCount,
                failCount = nextFailCount,
                lastCheckAt = now,
                isBlacklisted = nextBlacklisted,
                blacklistReason = reason,
            ),
        )
    }

    /** Снять пометку ЧС (после успешной перепроверки или вручную). */
    @Query("UPDATE server_check_stats SET isBlacklisted = 0, blacklistReason = NULL WHERE serverId = :serverId")
    suspend fun unblacklist(serverId: Long)

    /** Сбросить статистику сервера (например, после ручной перепроверки). */
    @Query("DELETE FROM server_check_stats WHERE serverId = :serverId")
    suspend fun resetStats(serverId: Long)
}
