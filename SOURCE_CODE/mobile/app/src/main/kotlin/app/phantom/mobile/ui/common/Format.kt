package app.phantom.mobile.ui.common

import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.stringResource
import app.phantom.mobile.R
import app.phantom.mobile.ui.theme.PhantomColors
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** Скорость передачи (байт/с) в человеческих единицах: «1.2 МБ/с», «340 КБ/с». */
@Composable
fun formatBps(bytesPerSecond: Long): String = when {
    bytesPerSecond >= 1_000_000 -> stringResource(R.string.traffic_mbps, bytesPerSecond / 1_000_000.0)
    bytesPerSecond >= 1_000 -> stringResource(R.string.traffic_kbps, bytesPerSecond / 1_000.0)
    else -> stringResource(R.string.traffic_bps, bytesPerSecond)
}

/** Объём (байт): «3.2 ГБ». */
@Composable
fun formatBytes(bytes: Long): String = when {
    bytes >= 1_000_000_000 -> stringResource(R.string.bytes_gb, bytes / 1_000_000_000.0)
    bytes >= 1_000_000 -> stringResource(R.string.bytes_mb, bytes / 1_000_000.0)
    bytes >= 1_000 -> stringResource(R.string.bytes_kb, bytes / 1_000.0)
    else -> stringResource(R.string.bytes_b, bytes)
}

/** Результат теста скорости (байт/с, как его пишет ядро) в мегабитах — так скорость пишут провайдеры. */
@Composable
fun formatMbit(bytesPerSecond: Long): String = stringResource(R.string.speed_mbit, bytesPerSecond * 8 / 1_000_000.0)

fun formatDate(epochSeconds: Long): String =
    SimpleDateFormat("dd.MM.yyyy", Locale.getDefault()).format(Date(epochSeconds * 1000))

/** Пинг в цвете: зелёный — быстро, жёлтый — терпимо, красный — медленно или недоступен. */
fun latencyColor(latencyMs: Int): Color = when {
    latencyMs < 0 -> PhantomColors.Red
    latencyMs == 0 -> PhantomColors.Gray
    latencyMs <= 300 -> PhantomColors.GreenLive
    latencyMs <= 800 -> PhantomColors.Yellow
    else -> PhantomColors.Red
}

/** Подпись пинга сервера: «84 мс», «недоступен» (−1 после неудачного замера), «—» (не мерили). */
@Composable
fun latencyText(latencyMs: Int): String = when {
    latencyMs > 0 -> stringResource(R.string.server_latency_ms, latencyMs)
    latencyMs < 0 -> stringResource(R.string.server_latency_unreachable)
    else -> stringResource(R.string.server_latency_unmeasured)
}

/** Только хост из URL подписки — сам URL (с токеном в query) на экране целиком не показываем. */
fun urlHost(url: String): String =
    runCatching { java.net.URI(url.trim()).host }.getOrNull()?.takeIf { it.isNotBlank() } ?: url.substringBefore('?').take(60)
