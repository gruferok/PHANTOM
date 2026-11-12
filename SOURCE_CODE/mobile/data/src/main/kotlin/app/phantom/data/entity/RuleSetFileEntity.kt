package app.phantom.data.entity

import androidx.room.Entity
import androidx.room.PrimaryKey

/** A downloaded sing-box rule-set file referenced by name from [RouteProfileEntity]/`RuleSpec.ruleSet`. */
@Entity(tableName = "rule_set_files")
data class RuleSetFileEntity(
    @PrimaryKey val name: String,
    val url: String,
    val localPath: String?,
    val downloadedAt: Long = 0,
    val lastError: String? = null,
)
