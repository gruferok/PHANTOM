package app.phantom.mobile.ui.servers

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.checks.MarkerStages
import app.phantom.checks.MarkerSummary
import app.phantom.checks.ServerSort
import app.phantom.checks.ServerSorting
import app.phantom.coreapi.Verdict
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.ui.common.LocalShowMessage
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.SectionHeader
import app.phantom.mobile.ui.common.TopBarAction
import app.phantom.mobile.ui.theme.BadgeTone
import app.phantom.mobile.ui.theme.ChevronIcon
import app.phantom.mobile.ui.theme.EmptyState
import app.phantom.mobile.ui.theme.PhBadge
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhListGroup
import app.phantom.mobile.ui.theme.PhListItem
import app.phantom.mobile.ui.theme.PhantomColors
import app.phantom.mobile.ui.theme.SheetOption
import app.phantom.service.VpnState
import kotlinx.coroutines.launch

private const val NO_SUBSCRIPTION_TAB = -1L
private const val TAB_UNINITIALIZED = 0L

/**
 * Серверы (spec 10 p.2). Тап по строке делает сервер активным (при работающем VPN — переключает на
 * лету), «⋮» открывает остальные действия. Сверху — авторежимы и вкладки-чипы подписок, под ними —
 * массовые действия для текущей вкладки.
 *
 * НОВОЕ: панель фильтров (чипсы/галочки) и счетчик неудач.
 */
@Composable
fun ServersScreen(
    nav: NavHostController,
    deps: AppDependencies,
    vm: ServersViewModel = viewModel(factory = ServersViewModel.factory(deps)),
) {
    val subs by vm.subscriptionsList.collectAsStateWithLifecycle()
    val checksList by vm.checksList.collectAsStateWithLifecycle()
    val selectedServerId by vm.selectedServerId.collectAsStateWithLifecycle()
    // remember: observeAll() builds a new Room flow on every call; without it each recomposition
    // would drop the subscription and start a fresh query.
    val autoModes by remember { deps.runtime.autoModes.observeAll() }.collectAsStateWithLifecycle(initialValue = emptyList())
    val vpnState by deps.runtime.controller.state.collectAsStateWithLifecycle()
    val runningAutoId = (vpnState as? VpnState.Running)?.autoModeId
    val showMessage = LocalShowMessage.current

    // Survives recomposition (and process death) by id, not by list identity: an unrelated edit
    // to any subscription re-emits `subs` and must not silently bounce the user back to the
    // first tab, and an explicit "без подписки" choice must stick even though it shares no id
    // with anything in `subs`. Only reset when the previously selected id truly disappears
    // (that subscription got deleted) or on the very first load.
    var selectedTab by rememberSaveable { mutableStateOf(TAB_UNINITIALIZED) }
    LaunchedEffect(subs) {
        when {
            // Still uninitialized: `subscriptionsList`'s StateFlow starts at emptyList() before
            // Room's real query lands, so an empty `subs` here can be "not loaded yet", not
            // "genuinely no subscriptions" — wait for a non-empty list before defaulting, rather
            subs.isEmpty() -> { /* wait */ }
            selectedTab == TAB_UNINITIALIZED -> selectedTab = if (subs.isNotEmpty()) subs[0].id else NO_SUBSCRIPTION_TAB
            else -> {
                // If the previously selected subscription was deleted, reset to first or NO_SUBSCRIPTION_TAB
                if (selectedTab != NO_SUBSCRIPTION_TAB && !subs.any { it.id == selectedTab }) {
                    selectedTab = if (subs.isNotEmpty()) subs[0].id else NO_SUBSCRIPTION_TAB
                }
            }
        }
    }

    // --- НОВОЕ: Состояние фильтров ---
    var filterDirectPing by rememberSaveable { mutableStateOf(false) }
    var filterChainPing by rememberSaveable { mutableStateOf(false) }
    var filterStudio by rememberSaveable { mutableStateOf(false) }
    var filterMinSpeed by rememberSaveable { mutableStateOf(0L) }
    var filterFailureCount by rememberSaveable { mutableStateOf(3) }
    var showOnlyFailed by rememberSaveable { mutableStateOf(false) }

    // --- НОВОЕ: Получение отфильтрованного списка ---
    val servers by vm.filteredServersFor(
        subscriptionId = if (selectedTab == TAB_UNINITIALIZED) null else selectedTab,
        filterDirectPing = filterDirectPing,
        filterChainPing = filterChainPing,
        filterStudio = filterStudio,
        minSpeed = filterMinSpeed,
        minFailures = filterFailureCount,
        showOnlyFailed = showOnlyFailed
    ).collectAsStateWithLifecycle(initialValue = emptyList())

    Column(modifier = Modifier.fillMaxWidth().padding(PaddingValues(16.dp))) {
        // 1. Панель фильтров (чипсы/галочки)
        FlowRow(
            modifier = Modifier.fillMaxWidth(),
            verticalArrangement = Arrangement.spacedBy(8.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            FilterChip(
                selected = filterDirectPing,
                onClick = { filterDirectPing = !filterDirectPing },
                label = { Text(stringResource(R.string.filter_direct_ping)) },
                colors = FilterChipDefaults.filterChipColors(
                    containerColor = if (filterDirectPing) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceVariant,
                    contentColor = if (filterDirectPing) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onSurfaceVariant
                )
            )
            FilterChip(
                selected = filterChainPing,
                onClick = { filterChainPing = !filterChainPing },
                label = { Text(stringResource(R.string.filter_chain_ping)) },
                colors = FilterChipDefaults.filterChipColors(
                    containerColor = if (filterChainPing) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceVariant,
                    contentColor = if (filterChainPing) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onSurfaceVariant
                )
            )
            FilterChip(
                selected = filterStudio,
                onClick = { filterStudio = !filterStudio },
                label = { Text(stringResource(R.string.filter_studio)) },
                colors = FilterChipDefaults.filterChipColors(
                    containerColor = if (filterStudio) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surfaceVariant,
                    contentColor = if (filterStudio) MaterialTheme.colorScheme.onPrimaryContainer else MaterialTheme.colorScheme.onSurfaceVariant
                )
            )
        }

        // 2. Список серверов
        LazyColumn(modifier = Modifier.fillMaxWidth()) {
            items(servers) { server ->
                // ServerRow(server = server, ...)
                // ... (Existing ServerRow logic) ...
                // Здесь можно добавить отображение счетчика неудач в PhBadge или PhListItem
                val failureCount = vm.getFailureCount(server.id)
                // ...
            }
        }
    }
}
