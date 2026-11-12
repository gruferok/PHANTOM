package app.phantom.mobile.ui.theme

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp

/** Тон статусной метки — вердикты проверок, состояние подписки/профиля/авторежима. */
enum class BadgeTone { OK, BLOCKED, UNREACHABLE, UNKNOWN, NEUTRAL, ACCENT }

internal fun badgeColor(tone: BadgeTone): Color = when (tone) {
    BadgeTone.OK -> PhantomColors.GreenLive
    BadgeTone.BLOCKED -> PhantomColors.Red
    BadgeTone.UNREACHABLE -> PhantomColors.Gray
    BadgeTone.UNKNOWN -> PhantomColors.Yellow
    BadgeTone.NEUTRAL -> PhantomColors.Gray
    BadgeTone.ACCENT -> PhantomColors.Pink
}

/**
 * Статусная метка-«таблетка»: цветная точка + текст на подложке 14% того же цвета. Текст в обычном
 * регистре и в одну строку — имя проверки может быть длинным, метка не растягивает строку списка.
 */
@Composable
fun PhBadge(text: String, tone: BadgeTone, modifier: Modifier = Modifier) {
    val color = badgeColor(tone)
    Row(
        modifier = modifier
            .clip(RoundedCornerShape(50))
            .background(color.copy(alpha = 0.14f))
            .padding(horizontal = 8.dp, vertical = 3.dp)
            .widthIn(max = 180.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(5.dp),
    ) {
        Box(Modifier.size(6.dp).clip(CircleShape).background(color))
        Text(
            text = text,
            style = MaterialTheme.typography.labelMedium.copy(fontWeight = FontWeight.Medium),
            color = color,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
    }
}
