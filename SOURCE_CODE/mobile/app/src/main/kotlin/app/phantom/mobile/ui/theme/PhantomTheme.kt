package app.phantom.mobile.ui.theme

import android.os.Build
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.ColorScheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp

/**
 * Цветовая схема Compose поверх [PhantomColors]. Тема только тёмная: `isSystemInDarkTheme()` здесь
 * намеренно не участвует — фирменный вид приложения тёмный при любых системных настройках.
 */
val PhantomColorScheme: ColorScheme = darkColorScheme(
    primary = PhantomColors.Pink,
    onPrimary = PhantomColors.White,
    primaryContainer = PhantomColors.PinkDim,
    onPrimaryContainer = PhantomColors.PinkLight,
    inversePrimary = PhantomColors.Pink2,
    secondary = PhantomColors.PinkLight,
    onSecondary = PhantomColors.Void,
    secondaryContainer = PhantomColors.PinkDim,
    onSecondaryContainer = PhantomColors.PinkLight,
    tertiary = PhantomColors.GreenLive,
    onTertiary = PhantomColors.Void,
    background = PhantomColors.Void,
    onBackground = PhantomColors.White,
    surface = PhantomColors.Void,
    onSurface = PhantomColors.White,
    surfaceVariant = PhantomColors.Layer,
    onSurfaceVariant = PhantomColors.Gray,
    surfaceTint = PhantomColors.Pink,
    inverseSurface = PhantomColors.White,
    inverseOnSurface = PhantomColors.Void,
    surfaceBright = PhantomColors.Layer,
    surfaceDim = PhantomColors.Void,
    surfaceContainerLowest = PhantomColors.Void,
    surfaceContainerLow = PhantomColors.Deep,
    surfaceContainer = PhantomColors.Deep,
    surfaceContainerHigh = PhantomColors.Surface,
    surfaceContainerHighest = PhantomColors.Layer,
    outline = PhantomColors.Gray2,
    outlineVariant = PhantomColors.Border,
    error = PhantomColors.Red,
    onError = PhantomColors.Void,
    errorContainer = Color(0xFF3D1616),
    onErrorContainer = Color(0xFFFFB4AB),
    scrim = Color.Black,
)

/** Скругления: мягкие, но не «пузырчатые» — карточки 16dp, поля и чипы 12dp, листы 28dp. */
val PhantomShapes: Shapes = Shapes(
    extraSmall = RoundedCornerShape(8.dp),
    small = RoundedCornerShape(12.dp),
    medium = RoundedCornerShape(16.dp),
    large = RoundedCornerShape(24.dp),
    extraLarge = RoundedCornerShape(28.dp),
)

/**
 * Розовое свечение (кнопка подключения в состоянии «подключено») — тонированный `Modifier.shadow`.
 * Работает только на API 28+ (`ambientColor`/`spotColor` требуют RenderNode); на более старых версиях
 * не применяется вовсе — иначе вместо розового свечения нарисуется обычная серая тень.
 */
fun Modifier.phantomGlow(
    visible: Boolean,
    shape: Shape,
    elevation: Dp = 24.dp,
    color: Color = PhantomColors.PinkGlow,
): Modifier = if (visible && Build.VERSION.SDK_INT >= 28) {
    shadow(elevation = elevation, shape = shape, ambientColor = color, spotColor = color)
} else {
    this
}

/**
 * Тема PHANTOM. Всегда тёмная. Системные панели прозрачные (edge-to-edge включает [MainActivity]),
 * отступы под них раздают `Scaffold`/`TopAppBar`/`NavigationBar`.
 */
@Composable
fun PhantomTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = PhantomColorScheme,
        typography = PhantomTypography,
        shapes = PhantomShapes,
        content = content,
    )
}
