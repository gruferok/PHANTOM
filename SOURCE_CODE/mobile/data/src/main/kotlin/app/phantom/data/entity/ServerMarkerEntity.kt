package app.phantom.data.entity

import androidx.room.Entity
import androidx.room.ForeignKey
import androidx.room.Index

/**
 * The last marker one test stage left on one address (the mobile counterpart of the desktop's
 * `profile_test_markers`). Testing is non-destructive: a failed stage writes a marker here and
 * nothing else — the address stays in its subscription and the lists can be sorted by markers.
 *
 * `clientStageId` is a stable id (`direct_ping`, `chain_ping`, `reference_speed`,
 * `service_check:<checkId>`, …), so a list can show *which* tests an address passes rather than
 * one collapsed verdict. Cascades away with its server.
 */
@Entity(
    tableName = "server_markers",
    primaryKeys = ["serverId", "stageId"],
    indices = [Index("stageId")],
    foreignKeys = [
        ForeignKey(entity = ServerEntity::class, parentColumns = ["id"], childColumns = ["serverId"], onDelete = ForeignKey.CASCADE),
    ],
)
data class ServerMarkerEntity(
    val serverId: Long,
    val stageId: String,
    val passed: Boolean,
    /** Milliseconds since the epoch; 0 means "never measured" and is not written. */
    val measuredAt: Long,
    val reason: String = "",
    /** -1 = not measured by this stage, as on the desktop: 0 would be a measurement. */
    val latencyMs: Long = -1,
    val dlBps: Long = -1,
    val ulBps: Long = -1,
)
