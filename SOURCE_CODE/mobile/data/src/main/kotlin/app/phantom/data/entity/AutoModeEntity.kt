package app.phantom.data.entity

import androidx.room.Entity
import androidx.room.PrimaryKey
import app.phantom.coreapi.auto.AutoModeConfig

/** A saved auto mode (spec 6). `mode` is stored as a JSON column since `AutoModeConfig` lives in
 * the JVM-only `:coreapi` module and can't itself carry Room annotations. */
@Entity(tableName = "auto_modes")
data class AutoModeEntity(
    @PrimaryKey(autoGenerate = true) val id: Long = 0,
    val mode: AutoModeConfig,
)
