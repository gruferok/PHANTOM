package app.phantom.data.repo

import app.phantom.data.dao.SubscriptionDao
import app.phantom.data.entity.SubscriptionEntity
import kotlinx.coroutines.flow.Flow

interface SubscriptionRepo {
    fun observeAll(): Flow<List<SubscriptionEntity>>
    suspend fun getById(id: Long): SubscriptionEntity?
    suspend fun insert(entity: SubscriptionEntity): Long
    suspend fun update(entity: SubscriptionEntity)
    suspend fun delete(id: Long)
}

class RoomSubscriptionRepo(private val dao: SubscriptionDao) : SubscriptionRepo {
    override fun observeAll(): Flow<List<SubscriptionEntity>> = dao.observeAll()
    override suspend fun getById(id: Long): SubscriptionEntity? = dao.getById(id)
    override suspend fun insert(entity: SubscriptionEntity): Long = dao.insert(entity)
    override suspend fun update(entity: SubscriptionEntity) = dao.update(entity)
    override suspend fun delete(id: Long) = dao.deleteById(id)
}
