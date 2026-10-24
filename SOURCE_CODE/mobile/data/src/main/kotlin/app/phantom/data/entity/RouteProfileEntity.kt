package app.phantom.data.entity

import androidx.room.Entity
import androidx.room.PrimaryKey
import app.phantom.config.route.RouteSpec

/** A named routing profile (spec 5.1). The active profile is tracked in [app.phantom.data.SettingsStore]. */
@Entity(tableName = "route_profiles")
data class RouteProfileEntity(
    @PrimaryKey(autoGenerate = true) val id: Long = 0,
    val name: String,
    val route: RouteSpec,
    val remoteUrl: String? = null,
    val autoUpdate: Boolean = false,
    val skipped: List<String> = emptyList(),
)
