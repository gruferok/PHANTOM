package app.phantom.data.entity

import androidx.room.Entity
import androidx.room.PrimaryKey
import kotlinx.serialization.Serializable

/** How one identity field resolves against the phone's own defaults (mirrors
 * `include/database/entities/SubIdentity.h`'s `FieldMode`). */
enum class FieldMode { INHERIT, OMIT, CUSTOM }

@Serializable
data class IdentityField(val mode: FieldMode = FieldMode.INHERIT, val value: String = "")

/** A per-subscription client persona (spec 5.1). Semantics match
 * `include/database/entities/SubIdentity.h` / `SubIdentity.cpp`, except the phone has no global
 * "send device headers" switch — see `:sub`'s `IdentityResolver`. */
@Entity(tableName = "identities")
data class IdentityEntity(
    @PrimaryKey(autoGenerate = true) val id: Long = 0,
    val name: String,
    val userAgent: IdentityField = IdentityField(),
    val hwid: IdentityField = IdentityField(),
    val os: IdentityField = IdentityField(),
    val osVersion: IdentityField = IdentityField(),
    val model: IdentityField = IdentityField(),
    val extraHeaders: List<List<String>> = emptyList(),
    val urlParams: List<List<String>> = emptyList(),
)
