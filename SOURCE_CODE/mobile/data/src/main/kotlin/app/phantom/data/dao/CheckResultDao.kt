package app.phantom.data.dao

import androidx.room.Dao
import androidx.room.Insert
import androidx.room.OnConflictStrategy
import androidx.room.Query
import app.phantom.data.entity.CheckResultEntity
import kotlinx.coroutines.flow.Flow

@Dao
interface CheckResultDao {
    /** A (serverId, checkId) result replaces whatever was recorded for that pair before. */
    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun upsert(entity: CheckResultEntity)

    @Query("SELECT * FROM check_results WHERE serverId = :serverId")
    suspend fun getForServer(serverId: Long): List<CheckResultEntity>

    @Query("SELECT * FROM check_results WHERE serverId = :serverId")
    fun observeForServer(serverId: Long): Flow<List<CheckResultEntity>>

    @Query("SELECT * FROM check_results WHERE serverId = :serverId AND checkId = :checkId")
    suspend fun get(serverId: Long, checkId: Long): CheckResultEntity?
}
