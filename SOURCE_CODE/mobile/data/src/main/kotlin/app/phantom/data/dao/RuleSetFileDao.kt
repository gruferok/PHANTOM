package app.phantom.data.dao

import androidx.room.Dao
import androidx.room.Insert
import androidx.room.OnConflictStrategy
import androidx.room.Query
import app.phantom.data.entity.RuleSetFileEntity
import kotlinx.coroutines.flow.Flow

@Dao
interface RuleSetFileDao {
    @Query("SELECT * FROM rule_set_files ORDER BY name")
    fun observeAll(): Flow<List<RuleSetFileEntity>>

    @Query("SELECT * FROM rule_set_files WHERE name = :name")
    suspend fun getByName(name: String): RuleSetFileEntity?

    @Insert(onConflict = OnConflictStrategy.REPLACE)
    suspend fun upsert(entity: RuleSetFileEntity)

    @Query("DELETE FROM rule_set_files WHERE name = :name")
    suspend fun deleteByName(name: String)
}
