package app.phantom.data.entity

import androidx.room.Entity
import androidx.room.Index
import androidx.room.PrimaryKey
import app.phantom.coreapi.CheckRuleSpec

/** A named service check (spec 5.1): matchers are `body_contains`, `status_equals`,
 * `header_contains`; the first matching rule decides the verdict. */
@Entity(tableName = "service_checks", indices = [Index(value = ["name"], unique = true)])
data class ServiceCheckEntity(
    @PrimaryKey(autoGenerate = true) val id: Long = 0,
    val name: String,
    val url: String,
    val method: String = "GET",
    val headers: List<List<String>> = emptyList(),
    val body: String = "",
    val rules: List<CheckRuleSpec> = emptyList(),
    val defaultVerdict: String = "unknown",
    val timeoutMs: Int = 8000,
    val authSapisid: String = "",
    val authOrigin: String = "",
)
