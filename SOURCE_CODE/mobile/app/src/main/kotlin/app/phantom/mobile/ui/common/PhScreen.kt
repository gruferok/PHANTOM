package app.phantom.mobile.ui.common

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import app.phantom.mobile.R
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhantomColors

/**
 * Короткое уведомление внизу экрана («Ссылка скопирована», «Сохранено»). Хост снекбара один на всё
 * приложение — его держит [app.phantom.mobile.nav.NavGraph], экраны только зовут эту функцию.
 */
val LocalShowMessage = staticCompositionLocalOf<(String) -> Unit> { {} }

/**
 * Каркас любого экрана: верхняя панель с заголовком, стрелкой «назад» (если [onBack] задан) и
 * действиями справа; [bottomBar] — закреплённая снизу главная кнопка формы («Сохранить»), которая
 * не уезжает при прокрутке и поднимается над клавиатурой.
 */
@Composable
fun PhScreen(
    title: String,
    onBack: (() -> Unit)? = null,
    actions: @Composable RowScope.() -> Unit = {},
    floatingActionButton: @Composable () -> Unit = {},
    bottomBar: (@Composable RowScope.() -> Unit)? = null,
    content: @Composable ColumnScope.() -> Unit,
) {
    Scaffold(
        containerColor = PhantomColors.Void,
        topBar = {
            TopAppBar(
                title = { Text(text = title, maxLines = 1, overflow = TextOverflow.Ellipsis) },
                navigationIcon = {
                    if (onBack != null) {
                        IconButton(onClick = onBack) {
                            Icon(imageVector = PhIcons.Back, contentDescription = stringResource(R.string.common_back))
                        }
                    }
                },
                actions = actions,
                colors = TopAppBarDefaults.topAppBarColors(
                    containerColor = PhantomColors.Void,
                    scrolledContainerColor = PhantomColors.Deep,
                ),
            )
        },
        floatingActionButton = floatingActionButton,
        bottomBar = {
            if (bottomBar != null) {
                Surface(color = PhantomColors.Void) {
                    Row(
                        modifier = Modifier.fillMaxWidth().navigationBarsPadding().imePadding().padding(horizontal = 16.dp, vertical = 12.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) { bottomBar() }
                }
            }
        },
    ) { padding ->
        Column(
            modifier = Modifier.fillMaxSize().padding(padding).consumeWindowInsets(padding).imePadding(),
            content = content,
        )
    }
}

/** Иконка-действие в верхней панели. [contentDescription] обязателен — его читает TalkBack. */
@Composable
fun TopBarAction(icon: ImageVector, contentDescription: String, onClick: () -> Unit, enabled: Boolean = true) {
    IconButton(onClick = onClick, enabled = enabled) { Icon(imageVector = icon, contentDescription = contentDescription) }
}

/**
 * Заголовок секции внутри экрана: короткое имя группы розовым и, по желанию, одна строка пояснения
 * серым — чтобы было понятно, зачем эта группа нужна, без похода в документацию.
 */
@Composable
fun SectionHeader(
    text: String,
    modifier: Modifier = Modifier,
    description: String? = null,
    action: (@Composable () -> Unit)? = null,
) {
    Row(modifier = modifier.fillMaxWidth().padding(top = 20.dp, bottom = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(modifier = Modifier.weight(1f)) {
            Text(text = text, style = MaterialTheme.typography.titleSmall, color = PhantomColors.Pink)
            if (description != null) {
                Text(
                    text = description,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
        action?.invoke()
    }
}
