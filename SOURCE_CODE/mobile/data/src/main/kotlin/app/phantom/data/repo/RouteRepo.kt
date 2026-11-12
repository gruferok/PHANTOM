package app.phantom.data.repo

import app.phantom.data.dao.RouteProfileDao
import app.phantom.data.entity.RouteProfileEntity
import kotlinx.coroutines.flow.Flow

interface RouteRepo {
    fun observeAll(): Flow<List<RouteProfileEntity>>
    suspend fun getById(id: Long): RouteProfileEntity?
    suspend fun insert(entity: RouteProfileEntity): Long
    suspend fun update(entity: RouteProfileEntity)
    suspend fun delete(id: Long)
}

class RoomRouteRepo(private val dao: RouteProfileDao) : RouteRepo {
    override fun observeAll(): Flow<List<RouteProfileEntity>> = dao.observeAll()
    override suspend fun getById(id: Long): RouteProfileEntity? = dao.getById(id)
    override suspend fun insert(entity: RouteProfileEntity): Long = dao.insert(entity)
    override suspend fun update(entity: RouteProfileEntity) = dao.update(entity)
    override suspend fun delete(id: Long) = dao.deleteById(id)
}
