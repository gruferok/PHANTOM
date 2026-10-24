package app.phantom.mobile.ui.more

import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.layout.Column
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.navigation.NavHostController
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.SectionHeader
import app.phantom.mobile.ui.theme.ChevronIcon
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhListGroup
import app.phantom.mobile.ui.theme.PhListItem

private data class Entry(val route: String, val title: Int, val subtitle: Int, val icon: ImageVector)

/**
 * «Ещё» — всё, что нужно реже, чем подключиться и выбрать сервер. Каждый пункт с одной строкой
 * пояснения: названия вроде «Личности» или «Проверки» без него непонятны тому, кто видит их впервые.
 */
@Composable
fun MoreScreen(nav: NavHostController) {
    val servers = listOf(
        Entry(Routes.SUBS, R.string.more_subs, R.string.more_subs_hint, PhIcons.Subscriptions),
        Entry(Routes.AUTO_MODES, R.string.more_auto, R.string.more_auto_hint, PhIcons.Bolt),
        Entry(Routes.CHECKS, R.string.more_checks, R.string.more_checks_hint, PhIcons.FactCheck),
        Entry(Routes.IDENTITIES, R.string.more_identities, R.string.more_identities_hint, PhIcons.Fingerprint),
    )
    val tools = listOf(
        Entry(Routes.IMPORT, R.string.more_import, R.string.more_import_hint, PhIcons.Download),
        Entry(Routes.SYNC, R.string.more_sync, R.string.more_sync_hint, PhIcons.Sync),
        Entry(Routes.LOG, R.string.more_log, R.string.more_log_hint, PhIcons.Article),
        Entry(Routes.SETTINGS, R.string.more_settings, R.string.more_settings_hint, PhIcons.Settings),
    )

    PhScreen(title = stringResource(R.string.tab_more)) {
        Column(modifier = Modifier.fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp)) {
            SectionHeader(text = stringResource(R.string.more_section_servers))
            Group(servers, nav)
            SectionHeader(text = stringResource(R.string.more_section_app))
            Group(tools, nav)
            Spacer(Modifier.height(24.dp))
        }
    }
}

@Composable
private fun Group(entries: List<Entry>, nav: NavHostController) {
    PhListGroup {
        entries.forEach { e ->
            PhListItem(
                title = stringResource(e.title),
                subtitle = stringResource(e.subtitle),
                icon = e.icon,
                onClick = { nav.navigate(e.route) },
                trailing = { ChevronIcon() },
            )
        }
    }
}
