package app.phantom.data.entity

import androidx.room.Entity
import androidx.room.ForeignKey
import androidx.room.Index
import androidx.room.PrimaryKey
import app.phantom.config.model.ServerSpec

/** One server (spec 5.1). `subscriptionId = null` means added by hand or produced "from rules"
 * (`fromRules = true`). `identityKey` (spec 5.3) is unique per subscription so a subscription
 * update can match a server back up across renames without duplicating it. Deleting the owning
 * subscription cascades to its servers and, through [CheckResultEntity]'s own cascade, to their
 * check results. */
@Entity(
    tableName = "servers",
    indices = [Index("subscriptionId"), Index(value = ["subscriptionId", "identityKey"], unique = true)],
    foreignKeys = [
        ForeignKey(
            entity = SubscriptionEntity::class,
            parentColumns = ["id"],
            childColumns = ["subscriptionId"],
            onDelete = ForeignKey.CASCADE,
        ),
    ],
)
data class ServerEntity(
    @PrimaryKey(autoGenerate = true) val id: Long = 0,
    val subscriptionId: Long?,
    val name: String,
    val link: String,
    val spec: ServerSpec,
    val identityKey: String,
    val latencyMs: Int = 0,
    val latencyAt: Long = 0,
    val dlBps: Long = 0,
    val ulBps: Long = 0,
    val speedAt: Long = 0,
    val exitIp: String? = null,
    val exitCountry: String? = null,
    val exitAt: Long = 0,
    val fromRules: Boolean = false,
    val order: Int = 0,
    // НОВОЕ: Счетчик неудач подряд (для автоматической пометки «в ЧС» после N неудач)
    val failureCount: Int = 0,
    val lastFailureAt: Long = 0,
    val isBlacklisted: Boolean = false,
)
