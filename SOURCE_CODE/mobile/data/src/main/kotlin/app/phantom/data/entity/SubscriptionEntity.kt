package app.phantom.data.entity

import androidx.room.Entity
import androidx.room.Index
import androidx.room.PrimaryKey

/** A subscription source (spec 5.1). `identityId` is a soft reference to [IdentityEntity]: an
 * identity being deleted should clear it rather than take the subscription down with it, so it
 * carries no foreign key constraint. */
@Entity(tableName = "subscriptions", indices = [Index(value = ["url"], unique = true)])
data class SubscriptionEntity(
    @PrimaryKey(autoGenerate = true) val id: Long = 0,
    val name: String,
    val url: String,
    val identityId: Long? = null,
    val autoUpdateHours: Int = 12,
    val lastUpdateAt: Long = 0,
    val lastUpdateError: String? = null,
    val unparsedCount: Int = 0,
    val unparsedSample: List<String> = emptyList(),
    val upload: Long = 0,
    val download: Long = 0,
    val total: Long = 0,
    val expire: Long = 0,
    val order: Int = 0,
    /**
     * The server this group trusts as its yardstick for chained tests ("how fast is this address
     * *through* a known-good server"). It may belong to **any** subscription — the desktop lets a
     * group point at a profile of another group for exactly this reason — so it is a soft
     * reference: a deleted server simply leaves `null` worth of meaning behind.
     */
    val referenceServerId: Long? = null,
)
