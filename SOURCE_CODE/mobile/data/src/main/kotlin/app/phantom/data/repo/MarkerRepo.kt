package app.phantom.data.repo

import app.phantom.checks.ServerMarker
import app.phantom.data.dao.ServerMarkerDao
import app.phantom.data.entity.ServerMarkerEntity
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.map

/** Markers as the rest of the app sees them: no Room types outside this repository. */
interface MarkerRepo {
    /** serverId -> stageId -> marker. One flow for the whole list, so sorting stays live. */
    fun observeAll(): Flow<Map<Long, Map<String, ServerMarker>>>
    fun observeForServer(serverId: Long): Flow<Map<String, ServerMarker>>
    suspend fun forServer(serverId: Long): Map<String, ServerMarker>
    suspend fun save(marker: ServerMarker, serverId: Long)
    suspend fun saveAll(markers: List<Pair<Long, ServerMarker>>)
    suspend fun clearForServer(serverId: Long)
    suspend fun clearStage(serverId: Long, stageId: String)
}

/** The mapping lives in one place so the entity and the model cannot drift apart. */
fun ServerMarkerEntity.toModel(): ServerMarker = ServerMarker(
    stageId = stageId,
    passed = passed,
    measuredAt = measuredAt,
    reason = reason,
    latencyMs = latencyMs,
    dlBps = dlBps,
    ulBps = ulBps,
)

fun ServerMarker.toEntity(serverId: Long): ServerMarkerEntity = ServerMarkerEntity(
    serverId = serverId,
    stageId = stageId,
    passed = passed,
    measuredAt = measuredAt,
    reason = reason,
    latencyMs = latencyMs,
    dlBps = dlBps,
    ulBps = ulBps,
)

class RoomMarkerRepo(private val dao: ServerMarkerDao) : MarkerRepo {
    override fun observeAll(): Flow<Map<Long, Map<String, ServerMarker>>> =
        dao.observeAll().map { rows ->
            rows.groupBy { it.serverId }.mapValues { (_, ofServer) ->
                ofServer.associate { it.stageId to it.toModel() }
            }
        }

    override fun observeForServer(serverId: Long): Flow<Map<String, ServerMarker>> =
        dao.observeForServer(serverId).map { rows -> rows.associate { it.stageId to it.toModel() } }

    override suspend fun forServer(serverId: Long): Map<String, ServerMarker> =
        dao.getForServer(serverId).associate { it.stageId to it.toModel() }

    override suspend fun save(marker: ServerMarker, serverId: Long) = dao.upsert(marker.toEntity(serverId))

    override suspend fun saveAll(markers: List<Pair<Long, ServerMarker>>) =
        dao.upsertAll(markers.map { (serverId, marker) -> marker.toEntity(serverId) })

    override suspend fun clearForServer(serverId: Long) = dao.clearForServer(serverId)

    override suspend fun clearStage(serverId: Long, stageId: String) = dao.clearStage(serverId, stageId)
}
