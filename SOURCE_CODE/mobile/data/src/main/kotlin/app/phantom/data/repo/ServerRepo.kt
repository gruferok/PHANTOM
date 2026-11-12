package app.phantom.data.repo

import app.phantom.data.dao.ServerDao
import app.phantom.data.entity.ServerEntity
import kotlinx.coroutines.flow.Flow

interface ServerRepo {
    fun observeAll(): Flow<List<ServerEntity>>
    fun observeForSubscription(subscriptionId: Long): Flow<List<ServerEntity>>
    suspend fun getForSubscription(subscriptionId: Long): List<ServerEntity>
    suspend fun getById(id: Long): ServerEntity?
    suspend fun insert(entity: ServerEntity): Long
    suspend fun update(entity: ServerEntity)
    suspend fun delete(id: Long)
    suspend fun deleteAll(ids: List<Long>)

    /** Persists a subscription merge in one DB transaction — see [ServerDao.applyMerge]. */
    suspend fun applyMerge(upserts: List<ServerEntity>, removedIds: List<Long>)
}

class RoomServerRepo(private val dao: ServerDao) : ServerRepo {
    override fun observeAll(): Flow<List<ServerEntity>> = dao.observeAll()
    override fun observeForSubscription(subscriptionId: Long): Flow<List<ServerEntity>> = dao.observeForSubscription(subscriptionId)
    override suspend fun getForSubscription(subscriptionId: Long): List<ServerEntity> = dao.getForSubscription(subscriptionId)
    override suspend fun getById(id: Long): ServerEntity? = dao.getById(id)
    override suspend fun insert(entity: ServerEntity): Long = dao.insert(entity)
    override suspend fun update(entity: ServerEntity) {
        dao.update(entity)
    }
    override suspend fun delete(id: Long) = dao.deleteById(id)
    override suspend fun deleteAll(ids: List<Long>) = dao.deleteByIds(ids)
    override suspend fun applyMerge(upserts: List<ServerEntity>, removedIds: List<Long>) = dao.applyMerge(upserts, removedIds)
}
