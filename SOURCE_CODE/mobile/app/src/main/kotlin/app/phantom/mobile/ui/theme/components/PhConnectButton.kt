package app.phantom.mobile.ui.theme

import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Icon
import androidx.compose.material3.ripple
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.scale
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.foundation.interaction.MutableInteractionSource

/** Визуальное состояние кнопки подключения. */
enum class ConnectVisual { OFF, CONNECTING, ON, ERROR }

/**
 * Большая круглая кнопка подключения — главный элемент приложения. Состояние читается без текста:
 * серая — выключено, бегущая жёлтая дуга — подключение, розовая со свечением и мягкой пульсацией —
 * подключено, красное кольцо — ошибка. Подпись о состоянии рисует вызывающий экран под кнопкой;
 * [description] уходит в TalkBack.
 */
@Composable
fun PhConnectButton(state: ConnectVisual, onClick: () -> Unit, description: String, modifier: Modifier = Modifier) {
    val reduced = PhantomMotion.reduced(LocalContext.current)
    val transition = rememberInfiniteTransition(label = "ph-connect")
    val halo by transition.animateFloat(
        initialValue = 1f,
        targetValue = if (state == ConnectVisual.ON && !reduced) 1.08f else 1f,
        animationSpec = infiniteRepeatable(tween(1600, easing = PhantomMotion.Easing), RepeatMode.Reverse),
        label = "ph-connect-halo",
    )
    val sweep by transition.animateFloat(
        initialValue = 0f,
        targetValue = 360f,
        animationSpec = infiniteRepeatable(tween(1100, easing = LinearEasing)),
        label = "ph-connect-sweep",
    )

    val fill by animateColorAsState(
        targetValue = when (state) {
            ConnectVisual.ON -> PhantomColors.Pink
            ConnectVisual.CONNECTING -> PhantomColors.Surface
            ConnectVisual.OFF, ConnectVisual.ERROR -> PhantomColors.Deep
        },
        animationSpec = tween(PhantomMotion.LONG, easing = PhantomMotion.Easing),
        label = "ph-connect-fill",
    )
    val ring by animateColorAsState(
        targetValue = when (state) {
            ConnectVisual.OFF -> PhantomColors.Border
            ConnectVisual.CONNECTING -> PhantomColors.Border
            ConnectVisual.ON -> PhantomColors.Pink
            ConnectVisual.ERROR -> PhantomColors.Red
        },
        animationSpec = tween(PhantomMotion.LONG, easing = PhantomMotion.Easing),
        label = "ph-connect-ring",
    )
    val iconColor by animateColorAsState(
        targetValue = when (state) {
            ConnectVisual.OFF -> PhantomColors.Gray
            ConnectVisual.CONNECTING -> PhantomColors.Yellow
            ConnectVisual.ON -> PhantomColors.White
            ConnectVisual.ERROR -> PhantomColors.Red
        },
        animationSpec = tween(PhantomMotion.LONG, easing = PhantomMotion.Easing),
        label = "ph-connect-icon",
    )

    Box(modifier = modifier.size(220.dp), contentAlignment = Alignment.Center) {
        // Мягкий ореол вокруг кнопки: виден только во включённом состоянии.
        if (state == ConnectVisual.ON) {
            Box(
                Modifier
                    .size(200.dp)
                    .scale(halo)
                    .clip(CircleShape)
                    .background(PhantomColors.Pink.copy(alpha = 0.12f)),
            )
        }
        Box(
            modifier = Modifier
                .size(172.dp)
                .phantomGlow(visible = state == ConnectVisual.ON, shape = CircleShape, elevation = 28.dp)
                .clip(CircleShape)
                .background(fill)
                .border(2.dp, ring, CircleShape)
                .clickable(
                    interactionSource = remember { MutableInteractionSource() },
                    indication = ripple(bounded = true),
                    enabled = state != ConnectVisual.CONNECTING,
                    role = Role.Button,
                    onClick = onClick,
                )
                .semantics { contentDescription = description },
            contentAlignment = Alignment.Center,
        ) {
            if (state == ConnectVisual.CONNECTING) {
                Canvas(modifier = Modifier.fillMaxSize().padding(3.dp)) {
                    drawArc(
                        color = PhantomColors.Yellow,
                        startAngle = if (reduced) -90f else sweep - 90f,
                        sweepAngle = 90f,
                        useCenter = false,
                        style = Stroke(width = 4.dp.toPx(), cap = StrokeCap.Round),
                    )
                }
            }
            Icon(imageVector = PhIcons.Power, contentDescription = null, tint = iconColor, modifier = Modifier.size(64.dp))
        }
    }
}

/** Цвет подписи состояния под кнопкой — тот же язык цветов, что у самой кнопки. */
fun connectStateColor(state: ConnectVisual): Color = when (state) {
    ConnectVisual.OFF -> PhantomColors.Gray
    ConnectVisual.CONNECTING -> PhantomColors.Yellow
    ConnectVisual.ON -> PhantomColors.GreenLive
    ConnectVisual.ERROR -> PhantomColors.Red
}
