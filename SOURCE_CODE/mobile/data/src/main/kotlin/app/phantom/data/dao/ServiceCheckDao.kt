package app.phantom.data.dao

import androidx.room.Dao
import androidx.room.Insert
import androidx.room.Query
import androidx.room.Update
import app.phantom.data.entity.ServiceCheckEntity
import kotlinx.coroutines.flow.Flow

@Dao
interface ServiceCheckDao {
    @Query("SELECT * FROM service_checks ORDER BY name")
    fun observeAll(): Flow<List<ServiceCheckEntity>>

    @Query("SELECT * FROM service_checks WHERE id = :id")
    suspend fun getById(id: Long): ServiceCheckEntity?

    @Insert
    suspend fun insert(entity: ServiceCheckEntity): Long

    @Update
    suspend fun update(entity: ServiceCheckEntity)

    @Query("DELETE FROM service_checks WHERE id = :id")
    suspend fun deleteById(id: Long)
}
