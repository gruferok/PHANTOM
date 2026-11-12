package app.phantom.mobile.ui.theme

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.Icon
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp

/**
 * Вид кнопки. На экране одна [Primary] — главное действие (сохранить, подключить, импортировать);
 * [Tonal] — частые второстепенные, [Outlined] — альтернативные, [Text] — лёгкие действия в строках
 * и тулбарах, [Danger] — необратимые (удалить), всегда за подтверждением.
 */
enum class PhButtonKind { Primary, Tonal, Outlined, Text, Danger }

/** Кнопка PHANTOM: скруглённая «таблетка», высота не ниже 48dp (минимальная зона касания). */
@Composable
fun PhButton(
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    kind: PhButtonKind = PhButtonKind.Primary,
    enabled: Boolean = true,
    icon: ImageVector? = null,
) {
    val content: @Composable RowScope.() -> Unit = {
        if (icon != null) {
            Icon(imageVector = icon, contentDescription = null, modifier = Modifier.size(18.dp))
            Spacer(Modifier.width(8.dp))
        }
        Text(text = text, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
    val sized = modifier.heightIn(min = 48.dp)
    val padding = if (icon != null) PaddingValues(start = 16.dp, end = 20.dp) else ButtonDefaults.ContentPadding
    when (kind) {
        PhButtonKind.Primary -> Button(onClick = onClick, modifier = sized, enabled = enabled, contentPadding = padding, content = content)
        PhButtonKind.Tonal -> FilledTonalButton(onClick = onClick, modifier = sized, enabled = enabled, contentPadding = padding, content = content)
        PhButtonKind.Outlined -> OutlinedButton(
            onClick = onClick,
            modifier = sized,
            enabled = enabled,
            contentPadding = padding,
            border = BorderStroke(1.dp, if (enabled) PhantomColors.Gray2 else PhantomColors.Border),
            content = content,
        )
        PhButtonKind.Text -> TextButton(onClick = onClick, modifier = sized, enabled = enabled, content = content)
        PhButtonKind.Danger -> TextButton(
            onClick = onClick,
            modifier = sized,
            enabled = enabled,
            colors = ButtonDefaults.textButtonColors(contentColor = PhantomColors.Red),
            content = content,
        )
    }
}
