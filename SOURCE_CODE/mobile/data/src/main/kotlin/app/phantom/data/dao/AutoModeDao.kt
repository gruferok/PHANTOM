package app.phantom.data.dao

import androidx.room.Dao
import androidx.room.Insert
import androidx.room.Query
import androidx.room.Update
import app.phantom.data.entity.AutoModeEntity
import kotlinx.coroutines.flow.Flow

@Dao
interface AutoModeDao {
    @Query("SELECT * FROM auto_modes")
    fun observeAll(): Flow<List<AutoModeEntity>>

    @Query("SELECT * FROM auto_modes WHERE id = :id")
    suspend fun getById(id: Long): AutoModeEntity?

    @Insert
    suspend fun insert(entity: AutoModeEntity): Long

    @Update
    suspend fun update(entity: AutoModeEntity)

    @Query("DELETE FROM auto_modes WHERE id = :id")
    suspend fun deleteById(id: Long)
}
