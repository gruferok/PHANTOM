package app.phantom.data.repo

import app.phantom.data.dao.IdentityDao
import app.phantom.data.entity.IdentityEntity
import kotlinx.coroutines.flow.Flow

interface IdentityRepo {
    fun observeAll(): Flow<List<IdentityEntity>>
    suspend fun getById(id: Long): IdentityEntity?
    suspend fun insert(entity: IdentityEntity): Long
    suspend fun update(entity: IdentityEntity)
    suspend fun delete(id: Long)
}

class RoomIdentityRepo(private val dao: IdentityDao) : IdentityRepo {
    override fun observeAll(): Flow<List<IdentityEntity>> = dao.observeAll()
    override suspend fun getById(id: Long): IdentityEntity? = dao.getById(id)
    override suspend fun insert(entity: IdentityEntity): Long = dao.insert(entity)
    override suspend fun update(entity: IdentityEntity) = dao.update(entity)
    override suspend fun delete(id: Long) = dao.deleteById(id)
}
