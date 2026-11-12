package app.phantom.data.entity

import androidx.room.ColumnInfo
import androidx.room.Entity
import androidx.room.ForeignKey
import androidx.room.Index

/**
 * Счетчик проверок и статус ЧС для одного сервера.
 *
 * Тестирование не destructive: неудачная проверка не удаляет сервер, а пишет здесь счетчик.
 * После [FAIL_THRESHOLD_DEFAULT] неудач подряд сервер помечается isBlacklisted = true —
 * фильтр может скрыть его из списка, но сервер остаётся в БД и доступен для перепроверки.
 *
 * Успешная проверка сбрасывает failCount в 0 и isBlacklisted в false.
 */
@Entity(
    tableName = "server_check_stats",
    primaryKeys = ["serverId"],
    indices = [Index("isBlacklisted"), Index("failCount")],
    foreignKeys = [
        ForeignKey(
            entity = ServerEntity::class,
            parentColumns = ["id"],
            childColumns = ["serverId"],
            onDelete = ForeignKey.CASCADE,
        ),
    ],
)
data class ServerCheckStatsEntity(
    @ColumnInfo(name = "serverId")
    val serverId: Long,
    /** Общее число проверок (пинг + проверка + скорость + план). */
    @ColumnInfo(name = "checkCount", defaultValue = "0")
    val checkCount: Int = 0,
    /** Число неудач подряд. Сбрасывается в 0 после любой успешной проверки. */
    @ColumnInfo(name = "failCount", defaultValue = "0")
    val failCount: Int = 0,
    /** Время последней проверки (epoch ms). 0 = никогда не проверялся. */
    @ColumnInfo(name = "lastCheckAt", defaultValue = "0")
    val lastCheckAt: Long = 0,
    /** Попал в ЧС после превышения порога неудач. */
    @ColumnInfo(name = "isBlacklisted", defaultValue = "0")
    val isBlacklisted: Boolean = false,
    /** Текстовая причина последнего занесения в ЧС (для показа в UI). */
    @ColumnInfo(name = "blacklistReason")
    val blacklistReason: String? = null,
)

/** Порог неудач подряд, после которого сервер попадает в ЧС. Владелец может скорректировать. */
const val FAIL_THRESHOLD_DEFAULT = 3
