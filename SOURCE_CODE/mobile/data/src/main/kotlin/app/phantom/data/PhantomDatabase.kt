package app.phantom.data

import androidx.room.Database
import androidx.room.RoomDatabase
import androidx.room.migration.Migration
import androidx.sqlite.db.SupportSQLiteDatabase
import androidx.room.TypeConverters
import app.phantom.data.dao.AutoModeDao
import app.phantom.data.dao.CheckResultDao
import app.phantom.data.dao.IdentityDao
import app.phantom.data.dao.RouteProfileDao
import app.phantom.data.dao.RuleSetFileDao
import app.phantom.data.dao.ServerCheckStatsDao
import app.phantom.data.dao.ServerDao
import app.phantom.data.dao.ServerMarkerDao
import app.phantom.data.dao.ServiceCheckDao
import app.phantom.data.dao.SubscriptionDao
import app.phantom.data.entity.AutoModeEntity
import app.phantom.data.entity.CheckResultEntity
import app.phantom.data.entity.IdentityEntity
import app.phantom.data.entity.RouteProfileEntity
import app.phantom.data.entity.RuleSetFileEntity
import app.phantom.data.entity.ServerCheckStatsEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.ServerMarkerEntity
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.data.entity.SubscriptionEntity

@Database(
    entities = [
        SubscriptionEntity::class,
        ServerEntity::class,
        IdentityEntity::class,
        RouteProfileEntity::class,
        ServiceCheckEntity::class,
        CheckResultEntity::class,
        RuleSetFileEntity::class,
        AutoModeEntity::class,
        ServerMarkerEntity::class,
        ServerCheckStatsEntity::class,
    ],
    version = 3,
    exportSchema = true,
)
@TypeConverters(Converters::class)
abstract class PhantomDatabase : RoomDatabase() {
    abstract fun subscriptions(): SubscriptionDao
    abstract fun servers(): ServerDao
    abstract fun identities(): IdentityDao
    abstract fun routeProfiles(): RouteProfileDao
    abstract fun serviceChecks(): ServiceCheckDao
    abstract fun checkResults(): CheckResultDao
    abstract fun ruleSetFiles(): RuleSetFileDao
    abstract fun autoModes(): AutoModeDao
    abstract fun serverMarkers(): ServerMarkerDao
    abstract fun serverCheckStats(): ServerCheckStatsDao

    companion object {
        /**
         * v2: per-address test markers and the reference server of a subscription. Both are
         * additive, so an upgrade keeps every existing row.
         *
         * The desktop reached "markers instead of deletion" the same way: a new table and a new
         * column, no data rewritten. A missing migration would be worse than the feature not
         * existing at all — Room refuses to open an unhandled version.
         */
        val MIGRATION_1_2 = object : Migration(1, 2) {
            override fun migrate(db: SupportSQLiteDatabase) {
                db.execSQL("ALTER TABLE `subscriptions` ADD COLUMN `referenceServerId` INTEGER DEFAULT NULL")
                db.execSQL(
                    """
                    CREATE TABLE IF NOT EXISTS `server_markers` (
                        `serverId` INTEGER NOT NULL,
                        `stageId` TEXT NOT NULL,
                        `passed` INTEGER NOT NULL,
                        `measuredAt` INTEGER NOT NULL,
                        `reason` TEXT NOT NULL,
                        `latencyMs` INTEGER NOT NULL,
                        `dlBps` INTEGER NOT NULL,
                        `ulBps` INTEGER NOT NULL,
                        PRIMARY KEY(`serverId`, `stageId`),
                        FOREIGN KEY(`serverId`) REFERENCES `servers`(`id`) ON UPDATE NO ACTION ON DELETE CASCADE
                    )
                    """.trimIndent(),
                )
                db.execSQL("CREATE INDEX IF NOT EXISTS `index_server_markers_stageId` ON `server_markers` (`stageId`)")
            }
        }

        /** v3: per-server check statistics and blacklist status. Additive — existing rows untouched. */
        val MIGRATION_2_3 = object : Migration(2, 3) {
            override fun migrate(db: SupportSQLiteDatabase) {
                db.execSQL(
                    """
                    CREATE TABLE IF NOT EXISTS `server_check_stats` (
                        `serverId` INTEGER NOT NULL,
                        `checkCount` INTEGER NOT NULL DEFAULT 0,
                        `failCount` INTEGER NOT NULL DEFAULT 0,
                        `lastCheckAt` INTEGER NOT NULL DEFAULT 0,
                        `isBlacklisted` INTEGER NOT NULL DEFAULT 0,
                        `blacklistReason` TEXT,
                        PRIMARY KEY(`serverId`),
                        FOREIGN KEY(`serverId`) REFERENCES `servers`(`id`) ON UPDATE NO ACTION ON DELETE CASCADE
                    )
                    """.trimIndent(),
                )
                db.execSQL("CREATE INDEX IF NOT EXISTS `index_server_check_stats_isBlacklisted` ON `server_check_stats` (`isBlacklisted`)")
                db.execSQL("CREATE INDEX IF NOT EXISTS `index_server_check_stats_failCount` ON `server_check_stats` (`failCount`)")
            }
        }
    }
}
