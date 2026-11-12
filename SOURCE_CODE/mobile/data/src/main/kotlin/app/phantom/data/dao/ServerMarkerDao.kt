package app.phantom.data.dao

import androidx.room.Dao
import androidx.room.Insert
import androidx.room.OnConflictStrategy
import androidx.room.Query
import app.phantom.data.entity.ServerMarkerEntity
import kotlinx.coroutines.flow.Flow

@Dao
interface ServerMarkerDao {
    /** Every marker of every server: one flow per list keeps the sort live as a run writes markers. */
    @Query("SELECT * FROM server_markers")
    fun observeAll(): Flow<List<ServerMarkerEntity>>

    @Query("SELECT * FROM server_markers WHERE serverId = :serverId")
    fun observeForServer(serverId: Long): Flow<List<ServerMarkerEntity>>

    @Query("SELECT * FROM server_markers WHERE serverId = :serverId")
    suspend fun getForServer(serverId: Long): List<ServerMarkerEntity>

    /** A (server, stage) marker replaces the previous verdict for that pair. */
    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun upsert(entity: ServerMarkerEntity)

    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun upsertAll(entities: List<ServerMarkerEntity>)

    @Query("DELETE FROM server_markers WHERE serverId = :serverId")
    suspend fun clearForServer(serverId: Long)

    @Query("DELETE FROM server_markers WHERE serverId = :serverId AND stageId = :stageId")
    suspend fun clearStage(serverId: Long, stageId: String)
}
