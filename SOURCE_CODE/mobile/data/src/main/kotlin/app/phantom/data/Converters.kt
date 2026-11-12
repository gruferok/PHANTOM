package app.phantom.data

import androidx.room.TypeConverter
import app.phantom.config.model.ServerSpec
import app.phantom.config.route.RouteSpec
import app.phantom.coreapi.CheckRuleSpec
import app.phantom.coreapi.auto.AutoModeConfig
import app.phantom.data.entity.IdentityField
import kotlinx.serialization.decodeFromString
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json

/** Room `@TypeConverter`s for the JSON columns entities need (spec 5.1). Every method here is a
 * plain round trip through kotlinx.serialization; there is no other logic to keep in one place. */
class Converters {
    // encodeDefaults: a stored row must not silently change meaning if a default value in code
    // changes later — every field goes into the column's JSON explicitly.
    private val json = Json { ignoreUnknownKeys = true; encodeDefaults = true }

    @TypeConverter
    fun serverSpecToJson(value: ServerSpec): String = json.encodeToString(value)

    @TypeConverter
    fun serverSpecFromJson(value: String): ServerSpec = json.decodeFromString(value)

    @TypeConverter
    fun routeSpecToJson(value: RouteSpec): String = json.encodeToString(value)

    @TypeConverter
    fun routeSpecFromJson(value: String): RouteSpec = json.decodeFromString(value)

    @TypeConverter
    fun identityFieldToJson(value: IdentityField): String = json.encodeToString(value)

    @TypeConverter
    fun identityFieldFromJson(value: String): IdentityField = json.decodeFromString(value)

    @TypeConverter
    fun autoModeConfigToJson(value: AutoModeConfig): String = json.encodeToString(value)

    @TypeConverter
    fun autoModeConfigFromJson(value: String): AutoModeConfig = json.decodeFromString(value)

    @TypeConverter
    fun stringListToJson(value: List<String>): String = json.encodeToString(value)

    @TypeConverter
    fun stringListFromJson(value: String): List<String> = json.decodeFromString(value)

    @TypeConverter
    fun stringListListToJson(value: List<List<String>>): String = json.encodeToString(value)

    @TypeConverter
    fun stringListListFromJson(value: String): List<List<String>> = json.decodeFromString(value)

    @TypeConverter
    fun checkRuleListToJson(value: List<CheckRuleSpec>): String = json.encodeToString(value)

    @TypeConverter
    fun checkRuleListFromJson(value: String): List<CheckRuleSpec> = json.decodeFromString(value)
}
