package app.phantom.data.repo

import app.phantom.data.dao.AutoModeDao
import app.phantom.data.entity.AutoModeEntity
import kotlinx.coroutines.flow.Flow

interface AutoModeRepo {
    fun observeAll(): Flow<List<AutoModeEntity>>
    suspend fun getById(id: Long): AutoModeEntity?
    suspend fun insert(entity: AutoModeEntity): Long
    suspend fun update(entity: AutoModeEntity)
    suspend fun delete(id: Long)
}

class RoomAutoModeRepo(private val dao: AutoModeDao) : AutoModeRepo {
    override fun observeAll(): Flow<List<AutoModeEntity>> = dao.observeAll()
    override suspend fun getById(id: Long): AutoModeEntity? = dao.getById(id)
    override suspend fun insert(entity: AutoModeEntity): Long = dao.insert(entity)
    override suspend fun update(entity: AutoModeEntity) = dao.update(entity)
    override suspend fun delete(id: Long) = dao.deleteById(id)
}
