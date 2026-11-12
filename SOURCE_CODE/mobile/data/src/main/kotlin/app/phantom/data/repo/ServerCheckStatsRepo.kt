package app.phantom.data.repo

import app.phantom.data.dao.ServerCheckStatsDao
import app.phantom.data.entity.FAIL_THRESHOLD_DEFAULT
import app.phantom.data.entity.ServerCheckStatsEntity
import kotlinx.coroutines.flow.Flow

interface ServerCheckStatsRepo {

    /** Статистика одного сервера (null если ещё не проверялся). */
    suspend fun getForServer(serverId: Long): ServerCheckStatsEntity?

    /** Поток статистики одного сервера. */
    fun observeForServer(serverId: Long): Flow<ServerCheckStatsEntity?>

    /** Все серверы в ЧС. */
    fun observeBlacklisted(): Flow<List<ServerCheckStatsEntity>>

    /** Все серверы с failCount >= threshold. */
    fun observeWithFailCountAtLeast(threshold: Int): Flow<List<ServerCheckStatsEntity>>

    /** Статистика всех серверов: для фильтрации списка. */
    fun observeAll(): Flow<List<ServerCheckStatsEntity>>

    /**
     * Записать результат одной проверки. Обновляет checkCount, failCount, lastCheckAt,
     * и isBlacklisted при достижении порога.
     */
    suspend fun recordCheck(
        serverId: Long,
        passed: Boolean,
        now: Long,
        failThreshold: Int = FAIL_THRESHOLD_DEFAULT,
    )

    /** Снять пометку ЧС с сервера. */
    suspend fun unblacklist(serverId: Long)

    /** Сбросить всю статистику сервера. */
    suspend fun resetStats(serverId: Long)
}

class RoomServerCheckStatsRepo(private val dao: ServerCheckStatsDao) : ServerCheckStatsRepo {

    override suspend fun getForServer(serverId: Long): ServerCheckStatsEntity? =
        dao.getForServer(serverId)

    override fun observeForServer(serverId: Long): Flow<ServerCheckStatsEntity?> =
        dao.observeForServer(serverId)

    override fun observeBlacklisted(): Flow<List<ServerCheckStatsEntity>> =
        dao.observeBlacklisted()

    override fun observeWithFailCountAtLeast(threshold: Int): Flow<List<ServerCheckStatsEntity>> =
        dao.observeWithFailCountAtLeast(threshold)

    override fun observeAll(): Flow<List<ServerCheckStatsEntity>> = dao.observeAll()

    override suspend fun recordCheck(
        serverId: Long,
        passed: Boolean,
        now: Long,
        failThreshold: Int,
    ) {
        dao.recordCheck(serverId, passed, now, failThreshold)
    }

    override suspend fun unblacklist(serverId: Long) {
        dao.unblacklist(serverId)
    }

    override suspend fun resetStats(serverId: Long) {
        dao.resetStats(serverId)
    }
}
