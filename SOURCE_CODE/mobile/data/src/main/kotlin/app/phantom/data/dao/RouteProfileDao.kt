package app.phantom.data.dao

import androidx.room.Dao
import androidx.room.Insert
import androidx.room.Query
import androidx.room.Update
import app.phantom.data.entity.RouteProfileEntity
import kotlinx.coroutines.flow.Flow

@Dao
interface RouteProfileDao {
    @Query("SELECT * FROM route_profiles ORDER BY name")
    fun observeAll(): Flow<List<RouteProfileEntity>>

    @Query("SELECT * FROM route_profiles WHERE id = :id")
    suspend fun getById(id: Long): RouteProfileEntity?

    @Insert
    suspend fun insert(entity: RouteProfileEntity): Long

    @Update
    suspend fun update(entity: RouteProfileEntity)

    @Query("DELETE FROM route_profiles WHERE id = :id")
    suspend fun deleteById(id: Long)
}
