package app.phantom.data.repo

import app.phantom.data.dao.CheckResultDao
import app.phantom.data.dao.ServiceCheckDao
import app.phantom.data.entity.CheckResultEntity
import app.phantom.data.entity.ServiceCheckEntity
import kotlinx.coroutines.flow.Flow

interface CheckRepo {
    fun observeChecks(): Flow<List<ServiceCheckEntity>>
    suspend fun getCheck(id: Long): ServiceCheckEntity?
    suspend fun insertCheck(entity: ServiceCheckEntity): Long
    suspend fun updateCheck(entity: ServiceCheckEntity)
    suspend fun deleteCheck(id: Long)

    suspend fun recordResult(result: CheckResultEntity)
    suspend fun resultsForServer(serverId: Long): List<CheckResultEntity>
    fun observeResultsForServer(serverId: Long): Flow<List<CheckResultEntity>>
}

class RoomCheckRepo(
    private val checkDao: ServiceCheckDao,
    private val resultDao: CheckResultDao,
) : CheckRepo {
    override fun observeChecks(): Flow<List<ServiceCheckEntity>> = checkDao.observeAll()
    override suspend fun getCheck(id: Long): ServiceCheckEntity? = checkDao.getById(id)
    override suspend fun insertCheck(entity: ServiceCheckEntity): Long = checkDao.insert(entity)
    override suspend fun updateCheck(entity: ServiceCheckEntity) = checkDao.update(entity)
    override suspend fun deleteCheck(id: Long) = checkDao.deleteById(id)

    override suspend fun recordResult(result: CheckResultEntity) = resultDao.upsert(result)
    override suspend fun resultsForServer(serverId: Long): List<CheckResultEntity> = resultDao.getForServer(serverId)
    override fun observeResultsForServer(serverId: Long): Flow<List<CheckResultEntity>> = resultDao.observeForServer(serverId)
}
