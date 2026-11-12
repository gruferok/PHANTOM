package app.phantom.mobile.ui.theme

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.material3.Checkbox
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp

/** Один вариант выбора: значение + подпись. */
data class Choice<T>(val value: T, val label: String)

/**
 * Сегментированный переключатель на 2-3 коротких варианта (метод запроса, режим поля личности,
 * сортировка). Выбор всегда виден целиком, в отличие от выпадающего списка.
 */
@Composable
fun <T> PhSegmented(choices: List<Choice<T>>, selected: T, onSelect: (T) -> Unit, modifier: Modifier = Modifier) {
    SingleChoiceSegmentedButtonRow(modifier = modifier.fillMaxWidth()) {
        choices.forEachIndexed { index, choice ->
            SegmentedButton(
                selected = choice.value == selected,
                onClick = { onSelect(choice.value) },
                shape = SegmentedButtonDefaults.itemShape(index = index, count = choices.size),
                colors = SegmentedButtonDefaults.colors(
                    activeContainerColor = PhantomColors.PinkDim,
                    activeContentColor = PhantomColors.PinkLight,
                    inactiveContainerColor = PhantomColors.Deep,
                    activeBorderColor = PhantomColors.Border,
                    inactiveBorderColor = PhantomColors.Border,
                ),
                label = { Text(choice.label, maxLines = 1, overflow = TextOverflow.Ellipsis) },
            )
        }
    }
}

/** Чипы выбора — когда вариантов больше трёх или подписи длинные: переносятся на новые строки. */
@Composable
fun <T> PhChoiceChips(
    choices: List<Choice<T>>,
    isSelected: (T) -> Boolean,
    onClick: (T) -> Unit,
    modifier: Modifier = Modifier,
    colorOf: (T) -> Color? = { null },
) {
    FlowRow(modifier = modifier, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        choices.forEach { choice ->
            val selected = isSelected(choice.value)
            val tint = colorOf(choice.value)
            FilterChip(
                selected = selected,
                onClick = { onClick(choice.value) },
                label = { Text(choice.label, maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = Modifier.widthIn(max = 220.dp)) },
                leadingIcon = if (selected) ({ Icon(PhIcons.Check, contentDescription = null, modifier = Modifier.size(18.dp)) }) else null,
                colors = FilterChipDefaults.filterChipColors(
                    containerColor = PhantomColors.Deep,
                    selectedContainerColor = tint?.copy(alpha = 0.18f) ?: PhantomColors.PinkDim,
                    selectedLabelColor = tint ?: PhantomColors.PinkLight,
                    selectedLeadingIconColor = tint ?: PhantomColors.PinkLight,
                ),
                border = FilterChipDefaults.filterChipBorder(
                    enabled = true,
                    selected = selected,
                    borderColor = PhantomColors.Border,
                    selectedBorderColor = Color.Transparent,
                ),
            )
        }
    }
}

/** Строка с переключателем: заголовок, пояснение, `Switch` справа; касание по всей строке. */
@Composable
fun SwitchRow(
    title: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
    subtitle: String? = null,
    icon: ImageVector? = null,
) {
    PhListItem(
        title = title,
        subtitle = subtitle,
        icon = icon,
        subtitleLines = 3,
        onClick = { onCheckedChange(!checked) },
        trailing = {
            Switch(
                checked = checked,
                onCheckedChange = null,
                colors = SwitchDefaults.colors(
                    checkedTrackColor = PhantomColors.Pink,
                    checkedThumbColor = PhantomColors.White,
                    uncheckedTrackColor = PhantomColors.Layer,
                    uncheckedBorderColor = PhantomColors.Gray2,
                    uncheckedThumbColor = PhantomColors.Gray,
                ),
            )
        },
    )
}

/** Строка с чекбоксом для множественного выбора (источники, проверки, приложения). */
@Composable
fun CheckRow(
    title: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
    subtitle: String? = null,
) {
    Surface(onClick = { onCheckedChange(!checked) }, color = Color.Transparent, modifier = Modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp).padding(horizontal = 8.dp, vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Checkbox(checked = checked, onCheckedChange = null, modifier = Modifier.padding(horizontal = 12.dp))
            Column(modifier = Modifier.weight(1f).padding(end = 8.dp)) {
                Text(text = title, style = MaterialTheme.typography.bodyLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
                if (subtitle != null) {
                    Text(
                        text = subtitle,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
        }
    }
}
