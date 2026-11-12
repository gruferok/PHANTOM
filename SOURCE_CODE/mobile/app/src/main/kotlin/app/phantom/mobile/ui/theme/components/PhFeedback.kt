package app.phantom.mobile.ui.theme

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import app.phantom.mobile.R

/**
 * Пустое состояние: вместо голого пустого экрана — иконка, что здесь будет, и что сделать дальше.
 * [actionText]/[onAction] — главное действие, [secondaryText]/[onSecondary] — альтернативное.
 */
@Composable
fun EmptyState(
    icon: ImageVector,
    title: String,
    message: String,
    modifier: Modifier = Modifier,
    actionText: String? = null,
    onAction: (() -> Unit)? = null,
    secondaryText: String? = null,
    onSecondary: (() -> Unit)? = null,
) {
    Column(
        modifier = modifier.fillMaxWidth().padding(horizontal = 32.dp, vertical = 40.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        IconTile(icon = icon, size = 72)
        Spacer(Modifier.height(20.dp))
        Text(text = title, style = MaterialTheme.typography.titleLarge, textAlign = TextAlign.Center)
        Spacer(Modifier.height(8.dp))
        Text(
            text = message,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.Center,
        )
        if (actionText != null && onAction != null) {
            Spacer(Modifier.height(24.dp))
            PhButton(text = actionText, onClick = onAction)
        }
        if (secondaryText != null && onSecondary != null) {
            Spacer(Modifier.height(8.dp))
            PhButton(text = secondaryText, onClick = onSecondary, kind = PhButtonKind.Text)
        }
    }
}

/** Тон плашки-подсказки. */
enum class BannerTone { INFO, WARNING, ERROR, SUCCESS }

/**
 * Плашка с пояснением, предупреждением или ошибкой — прямо в потоке экрана, там, где она относится
 * к делу (ошибка обновления подписки — в её карточке, а не во всплывашке).
 */
@Composable
fun InfoBanner(text: String, tone: BannerTone = BannerTone.INFO, modifier: Modifier = Modifier, maxLines: Int = Int.MAX_VALUE) {
    val (color, icon) = when (tone) {
        BannerTone.INFO -> PhantomColors.Gray to PhIcons.Info
        BannerTone.WARNING -> PhantomColors.Yellow to PhIcons.Warning
        BannerTone.ERROR -> PhantomColors.Red to PhIcons.Error
        BannerTone.SUCCESS -> PhantomColors.GreenLive to PhIcons.CheckCircle
    }
    Row(
        modifier = modifier
            .fillMaxWidth()
            .clip(MaterialTheme.shapes.small)
            .background(color.copy(alpha = if (tone == BannerTone.INFO) 0.08f else 0.12f))
            .padding(horizontal = 14.dp, vertical = 12.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Icon(imageVector = icon, contentDescription = null, tint = color, modifier = Modifier.size(20.dp))
        Text(
            text = text,
            style = MaterialTheme.typography.bodyMedium,
            color = if (tone == BannerTone.INFO) MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.onSurface,
            maxLines = maxLines,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(1f),
        )
    }
}

/** Подтверждение необратимого действия. Кнопка подтверждения — красная, отмена — по умолчанию. */
@Composable
fun ConfirmDialog(
    title: String,
    text: String,
    confirmText: String,
    onConfirm: () -> Unit,
    onDismiss: () -> Unit,
    destructive: Boolean = true,
) {
    AlertDialog(
        onDismissRequest = onDismiss,
        containerColor = PhantomColors.Surface,
        title = { Text(title) },
        text = { Text(text, color = MaterialTheme.colorScheme.onSurfaceVariant) },
        confirmButton = {
            TextButton(onClick = { onConfirm(); onDismiss() }) {
                Text(confirmText, color = if (destructive) PhantomColors.Red else PhantomColors.Pink)
            }
        },
        dismissButton = { TextButton(onClick = onDismiss) { Text(stringResource(R.string.common_cancel)) } },
    )
}
