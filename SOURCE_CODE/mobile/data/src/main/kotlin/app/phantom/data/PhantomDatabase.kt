package app.phantom.data

import androidx.room.Database
import androidx.room.RoomDatabase
import androidx.room.TypeConverters
import app.phantom.data.dao.AutoModeDao
import app.phantom.data.dao.CheckResultDao
import app.phantom.data.dao.IdentityDao
import app.phantom.data.dao.RouteProfileDao
import app.phantom.data.dao.RuleSetFileDao
import app.phantom.data.dao.ServerDao
import app.phantom.data.dao.ServiceCheckDao
import app.phantom.data.dao.SubscriptionDao
import app.phantom.data.entity.AutoModeEntity
import app.phantom.data.entity.CheckResultEntity
import app.phantom.data.entity.IdentityEntity
import app.phantom.data.entity.RouteProfileEntity
import app.phantom.data.entity.RuleSetFileEntity
import app.phantom.data.entity.ServerEntity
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
    ],
    version = 1,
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
}
