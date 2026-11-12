package app.phantom.data.entity

import androidx.room.Entity
import androidx.room.ForeignKey
import androidx.room.Index

/** The last result of one (server, check) pair. Cascades away with either its server or its
 * check, so results never outlive the thing they were measured against. */
@Entity(
    tableName = "check_results",
    primaryKeys = ["serverId", "checkId"],
    indices = [Index("checkId")],
    foreignKeys = [
        ForeignKey(entity = ServerEntity::class, parentColumns = ["id"], childColumns = ["serverId"], onDelete = ForeignKey.CASCADE),
        ForeignKey(entity = ServiceCheckEntity::class, parentColumns = ["id"], childColumns = ["checkId"], onDelete = ForeignKey.CASCADE),
    ],
)
data class CheckResultEntity(
    val serverId: Long,
    val checkId: Long,
    val verdict: String,
    val matchedRule: String,
    val status: Int,
    val at: Long,
)
