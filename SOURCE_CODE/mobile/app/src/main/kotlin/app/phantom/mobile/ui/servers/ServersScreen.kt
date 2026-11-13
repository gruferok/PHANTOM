package app.phantom.mobile.ui.servers

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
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
import app.phantom.coreapi.Verdict
import app.phantom.data.entity.ServerCheckStatsEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.mobile.ui.servers.ServerFilter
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
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhSheet
import app.phantom.mobile.ui.theme.SheetOption
import app.phantom.mobile.ui.theme.PhBadge
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhListGroup
import app.phantom.mobile.ui.theme.PhListItem
import app.phantom.mobile.ui.theme.PhSheet
import app.phantom.mobile.ui.theme.PhantomColors
import app.phantom.mobile.ui.theme.SheetOption
import app.phantom.service.VpnState

private const val NO_SUBSCRIPTION_TAB = -1L

/** Not yet decided — before the first [ServersViewModel.subscriptionsList] emission tells us
 * whether there's a subscription to default to. Room ids start at 1, so 0 is safe as a sentinel
 * (same convention "id == 0 means unset" used elsewhere in this app, e.g. a new route profile). */
private const val TAB_UNINITIALIZED = 0L

/**
 * Серверы (spec 10 p.2). Тап по строке делает сервер активным (при работающем VPN — переключает на
 * лету), «⋮» открывает остальные действия. Сверху — авторежимы и вкладки-чипы подписок, под ними —
 * массовые действия для текущей вкладки.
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
    var speedMenuOpen by remember { mutableStateOf(false) }
    var failMenuOpen by remember { mutableStateOf(false) }
    LaunchedEffect(subs) {
        when {
            // Still uninitialized: `subscriptionsList`'s StateFlow starts at emptyList() before
            // Room's real query lands, so an empty `subs` here can be "not loaded yet", not
            // "genuinely no subscriptions" — wait for a non-empty list before defaulting, rather
            // than locking onto "без подписки" and never reconsidering once data arrives.
            selectedTab == TAB_UNINITIALIZED -> if (subs.isNotEmpty()) selectedTab = subs.first().id
            // An explicit choice of "без подписки" is never overridden — it doesn't "disappear".
            selectedTab != NO_SUBSCRIPTION_TAB && subs.none { it.id == selectedTab } ->
                selectedTab = subs.firstOrNull()?.id ?: NO_SUBSCRIPTION_TAB
        }
    }
    val subscriptionId = selectedTab.takeIf { it != NO_SUBSCRIPTION_TAB && it != TAB_UNINITIALIZED }
    val sort by vm.sort.collectAsStateWithLifecycle()
    val serverFilter by vm.serverFilter.collectAsStateWithLifecycle()
    val reference by remember(subscriptionId) { vm.referenceServer(subscriptionId) }.collectAsStateWithLifecycle(initialValue = null)
    val servers by remember(subscriptionId) { vm.serversFor(subscriptionId) }.collectAsStateWithLifecycle(initialValue = emptyList())

    var menuServer by remember { mutableStateOf<ServerEntity?>(null) }
    var sortSheet by remember { mutableStateOf(false) }
    var referenceSheet by remember { mutableStateOf(false) }
    var checkPickerFor by remember { mutableStateOf<ServerEntity?>(null) }
    var runAllChecksPicker by remember { mutableStateOf(false) }
    val clipboard = LocalClipboardManager.current

    val msgSelected = stringResource(R.string.servers_msg_selected)
    val msgPinging = stringResource(R.string.servers_msg_pinging)
    val msgChecking = stringResource(R.string.servers_msg_checking)
    val msgSpeed = stringResource(R.string.servers_msg_speed)
    val msgSpeedAll = stringResource(R.string.servers_msg_speed_all)
    val msgCopied = stringResource(R.string.servers_msg_link_copied)
    val msgUnblacklisted = stringResource(R.string.servers_menu_unblacklist_done)
    val msgStatsReset = stringResource(R.string.servers_menu_reset_stats_done)
    val msgPlan = stringResource(R.string.servers_msg_plan)

    PhScreen(
        title = stringResource(R.string.servers_title),
        actions = {
            TopBarAction(icon = PhIcons.Subscriptions, contentDescription = stringResource(R.string.servers_manage_subs), onClick = { nav.navigate(Routes.SUBS) })
            TopBarAction(icon = PhIcons.Add, contentDescription = stringResource(R.string.servers_add), onClick = { nav.navigate(Routes.IMPORT) })
        },
    ) {
        LazyColumn(
            modifier = Modifier.weight(1f).fillMaxWidth(),
            contentPadding = PaddingValues(bottom = 24.dp),
        ) {
            if (autoModes.isNotEmpty()) {
                item {
                    SectionHeader(
                        text = stringResource(R.string.servers_auto_modes_kicker),
                        description = stringResource(R.string.servers_auto_modes_hint),
                        modifier = Modifier.padding(horizontal = 16.dp),
                    )
                    PhListGroup(modifier = Modifier.padding(horizontal = 16.dp)) {
                        autoModes.forEach { mode ->
                            PhListItem(
                                title = mode.mode.name,
                                icon = PhIcons.Bolt,
                                iconTint = if (mode.id == runningAutoId) PhantomColors.GreenLive else PhantomColors.Pink,
                                onClick = { nav.navigate(Routes.autoStatus(mode.id)) },
                                trailing = {
                                    if (mode.id == runningAutoId) PhBadge(text = stringResource(R.string.auto_running), tone = BadgeTone.OK) else ChevronIcon()
                                },
                            )
                        }
                    }
                }
            }

            if (subs.isNotEmpty()) {
                item {
                    SubscriptionTabs(subs = subs, selected = selectedTab, onSelect = { selectedTab = it })
                }
            }

            if (servers.isNotEmpty()) {
                item {
                    // Group actions for whichever tab is open, "без подписки" included; a FlowRow so
                    // three buttons wrap on a narrow screen instead of squeezing the count away.
                    Column(modifier = Modifier.fillMaxWidth().padding(start = 16.dp, end = 16.dp, top = 4.dp, bottom = 8.dp)) {
                        Text(
                            text = pluralStringResource(R.plurals.servers_count, servers.size, servers.size),
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                        FlowRow(
                            modifier = Modifier.fillMaxWidth().padding(top = 8.dp),
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                            verticalArrangement = Arrangement.spacedBy(8.dp),
                        ) {
                            PhButton(
                                text = stringResource(R.string.servers_ping_all),
                                kind = PhButtonKind.Tonal,
                                icon = PhIcons.Ping,
                                onClick = { vm.pingAll(subscriptionId); showMessage(msgPinging) },
                            )
                            PhButton(
                                text = stringResource(R.string.servers_speed_all),
                                kind = PhButtonKind.Tonal,
                                icon = PhIcons.Speed,
                                onClick = { vm.speedAll(subscriptionId); showMessage(msgSpeedAll) },
                            )
                            if (checksList.isNotEmpty()) {
                                PhButton(
                                    text = stringResource(R.string.servers_check_all),
                                    kind = PhButtonKind.Tonal,
                                    icon = PhIcons.FactCheck,
                                    onClick = { runAllChecksPicker = true },
                                )
                            }
                            PhButton(
                                text = stringResource(R.string.servers_run_plan),
                                kind = PhButtonKind.Tonal,
                                icon = PhIcons.Bolt,
                                onClick = { vm.runPlan(subscriptionId); showMessage(msgPlan) },
                            )
                            PhButton(
                                text = stringResource(R.string.servers_sort),
                                kind = PhButtonKind.Text,
                                icon = PhIcons.Tune,
                                onClick = { sortSheet = true },
                            )
                            PhButton(
                                text = reference?.name ?: stringResource(R.string.servers_reference_none),
                                kind = PhButtonKind.Text,
                                icon = PhIcons.Globe,
                                onClick = { referenceSheet = true },
                            )
                        }
                    }
                }
                // Панель фильтров серверов: чипсы для включения/выключения критериев.
                // Применяются все включённые фильтры одновременно (И-логика).
                item {
                    ServerFilterPanel(
                        filter = serverFilter,
                        onFilterChanged = { newFilter -> vm.setFilter { _ -> newFilter } },
                        onClear = { vm.clearFilters() },
                    )
                }

                items(servers, key = { it.id }) { server ->
                    val results by remember(server.id) { vm.resultsFor(server.id) }.collectAsStateWithLifecycle(initialValue = emptyList())
                    val markers by remember(server.id) { vm.markersFor(server.id) }.collectAsStateWithLifecycle(initialValue = emptyMap())
                    val stats by vm.observeStatsFor(server.id).collectAsStateWithLifecycle(initialValue = null)
                    ServerRow(
                        server = server,
                        verdicts = results.map { Verdict.of(it.verdict) },
                        markers = markers.values.toList(),
                        selected = server.id == selectedServerId,
                        stats = stats,
                        onClick = {
                            if (server.id != selectedServerId) {
                                vm.select(server.id)
                                showMessage(msgSelected)
                            }
                        },
                        onMore = { menuServer = server },
                        modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp),
                    )
                }
            } else {
                item {
                    if (subs.isEmpty()) {
                        EmptyState(
                            icon = PhIcons.Servers,
                            title = stringResource(R.string.servers_empty_title),
                            message = stringResource(R.string.servers_empty_text),
                            actionText = stringResource(R.string.servers_empty_add_sub),
                            onAction = { nav.navigate(Routes.subEdit(0L)) },
                            secondaryText = stringResource(R.string.servers_empty_import),
                            onSecondary = { nav.navigate(Routes.IMPORT) },
                        )
                    } else {
                        EmptyState(
                            icon = PhIcons.Servers,
                            title = stringResource(R.string.servers_empty_tab_title),
                            message = stringResource(R.string.servers_empty_tab_text),
                            actionText = if (subscriptionId != null) stringResource(R.string.servers_empty_tab_refresh) else null,
                            onAction = if (subscriptionId != null) ({ nav.navigate(Routes.subEdit(subscriptionId)) }) else null,
                        )
                    }
                }
            }
        }
    }

    menuServer?.let { server ->
        val isSelected = server.id == selectedServerId
        val stats by vm.observeStatsFor(server.id).collectAsStateWithLifecycle(initialValue = null)
        PhSheet(onDismiss = { menuServer = null }, title = server.name, subtitle = server.spec.protocol) {
            SheetOption(
                text = if (isSelected) stringResource(R.string.servers_menu_selected) else stringResource(R.string.servers_menu_select),
                icon = PhIcons.CheckCircle,
                enabled = !isSelected,
                onClick = { vm.select(server.id); showMessage(msgSelected); menuServer = null },
            )
            SheetOption(
                text = stringResource(R.string.servers_menu_ping),
                icon = PhIcons.Ping,
                onClick = { vm.pingOne(server.id); showMessage(msgPinging); menuServer = null },
            )
            SheetOption(
                text = stringResource(R.string.servers_menu_speed),
                subtitle = stringResource(R.string.servers_menu_speed_hint),
                icon = PhIcons.Speed,
                onClick = { vm.runSpeed(server.id); showMessage(msgSpeed); menuServer = null },
            )
            SheetOption(
                text = stringResource(R.string.servers_menu_check),
                subtitle = if (checksList.isEmpty()) stringResource(R.string.servers_menu_check_none) else null,
                icon = PhIcons.FactCheck,
                enabled = checksList.isNotEmpty(),
                onClick = { checkPickerFor = server; menuServer = null },
            )
            SheetOption(
                text = stringResource(R.string.servers_menu_copy_link),
                icon = PhIcons.Copy,
                onClick = { clipboard.setText(AnnotatedString(server.link)); showMessage(msgCopied); menuServer = null },
            )
            if (stats?.isBlacklisted == true) {
                SheetOption(
                    text = stringResource(R.string.servers_menu_unblacklist),
                    icon = PhIcons.Close,
                    onClick = { vm.unblacklist(server.id); showMessage(msgUnblacklisted); menuServer = null },
                )
            }
            if ((stats?.checkCount ?: 0) > 0 || (stats?.failCount ?: 0) > 0 || stats?.isBlacklisted == true) {
                SheetOption(
                    text = stringResource(R.string.servers_menu_reset_stats),
                    icon = PhIcons.FactCheck,
                    onClick = { vm.resetStats(server.id); showMessage(msgStatsReset); menuServer = null },
                )
            }
        }
    }

    checkPickerFor?.let { server ->
        PhSheet(onDismiss = { checkPickerFor = null }, title = stringResource(R.string.servers_check_picker_title), subtitle = server.name) {
            checksList.forEach { check ->
                SheetOption(
                    text = check.name,
                    icon = PhIcons.FactCheck,
                    onClick = { vm.runCheck(server.id, check.id); showMessage(msgChecking); checkPickerFor = null },
                )
            }
        }
    }

    if (sortSheet) {
        // The marker sorts are built from what the list actually has: a stage nobody has measured
        // yet would be an entry that orders every row equally.
        val allMarkers by remember { vm.markerIndex() }.collectAsStateWithLifecycle(initialValue = emptyMap())
        val stages = remember(allMarkers) { MarkerSummary.orderedStages(allMarkers.values.flatMap { it.values }) }
        val checkNames = checksList.associate { it.id to it.name }
        PhSheet(onDismiss = { sortSheet = false }, title = stringResource(R.string.servers_sort_title)) {
            val options = listOf(
                ServerSort.Manual to stringResource(R.string.servers_sort_manual),
                ServerSort.Latency to stringResource(R.string.servers_sort_latency),
                ServerSort.Speed to stringResource(R.string.servers_sort_speed),
                ServerSort.Name to stringResource(R.string.servers_sort_name),
                ServerSort.FailCount to stringResource(R.string.servers_sort_failcount),
                ServerSort.LastCheckAt to stringResource(R.string.servers_sort_lastcheckat),
            )
            options.forEach { (option, label) ->
                SheetOption(
                    text = label,
                    icon = if (sort == option) PhIcons.CheckCircle else PhIcons.Tune,
                    onClick = { vm.setSort(option); sortSheet = false },
                )
            }
            stages.forEach { stage ->
                val option = ServerSort.Marker(stage)
                SheetOption(
                    text = stringResource(R.string.servers_sort_marker, MarkerStages.displayName(stage, checkNames)),
                    icon = if (sort == option) PhIcons.CheckCircle else PhIcons.FactCheck,
                    onClick = { vm.setSort(option); sortSheet = false },
                )
            }
        }
    }

    if (referenceSheet) {
        val everyServer by remember { vm.allServers() }.collectAsStateWithLifecycle(initialValue = emptyList())
        PhSheet(
            onDismiss = { referenceSheet = false },
            title = stringResource(R.string.servers_reference_title),
            subtitle = stringResource(R.string.servers_reference_hint),
        ) {
            SheetOption(
                text = stringResource(R.string.servers_reference_none),
                icon = PhIcons.Close,
                onClick = { vm.setReference(subscriptionId, null); referenceSheet = false },
            )
            // Any server of any tab may be the yardstick: a good reference often lives in a
            // different subscription than the one being tested.
            everyServer.forEach { candidate ->
                SheetOption(
                    text = candidate.name,
                    subtitle = subs.firstOrNull { it.id == candidate.subscriptionId }?.name,
                    icon = if (candidate.id == reference?.id) PhIcons.CheckCircle else PhIcons.Globe,
                    onClick = { vm.setReference(subscriptionId, candidate.id); referenceSheet = false },
                )
            }
        }
    }

    if (runAllChecksPicker) {
        PhSheet(
            onDismiss = { runAllChecksPicker = false },
            title = stringResource(R.string.servers_check_picker_title),
            subtitle = stringResource(R.string.servers_check_all_hint),
        ) {
            checksList.forEach { check ->
                SheetOption(
                    text = check.name,
                    icon = PhIcons.FactCheck,
                    onClick = {
                        vm.runAllChecks(subscriptionId, check.id)
                        showMessage(msgChecking)
                        runAllChecksPicker = false
                    },
                )
            }
        }
    }
}

/**
 * Панель фильтров серверов: чипсы-галочки для включения/выключения критериев.
 * Применяются все включённые фильтры одновременно (И-логика).
 */
@Composable
private fun ServerFilterPanel(
    filter: ServerFilter,
    onFilterChanged: (ServerFilter) -> Unit,
    onClear: () -> Unit,
) {
    Column(modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp, top = 8.dp, bottom = 8.dp)) {
        Text(
            text = stringResource(R.string.servers_filter_title),
            style = MaterialTheme.typography.labelMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Spacer(modifier = Modifier.height(8.dp))
        FlowRow(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            FilterChip(
                checked = filter.showOnlyDirectPingPassed,
                onCheckedChange = { checked -> onFilterChanged(it.copy(showOnlyDirectPingPassed = checked)) },
                label = {
                    Text(
                        text = stringResource(R.string.servers_filter_direct_ping),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                },
                colors = FilterChipDefaults.filterChipColors(
                    containerColor = PhantomColors.Deep,
                    selectedContainerColor = PhantomColors.PinkDim,
                    selectedLabelColor = PhantomColors.PinkLight,
                ),
            )
            FilterChip(
                checked = filter.showOnlyChainPingPassed,
                onCheckedChange = { checked -> onFilterChanged(it.copy(showOnlyChainPingPassed = checked)) },
                label = {
                    Text(
                        text = stringResource(R.string.servers_filter_chain_ping),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                },
                colors = FilterChipDefaults.filterChipColors(
                    containerColor = PhantomColors.Deep,
                    selectedContainerColor = PhantomColors.PinkDim,
                    selectedLabelColor = PhantomColors.PinkLight,
                ),
            )
            FilterChip(
                checked = filter.showOnlyStudioAccess,
                onCheckedChange = { checked -> onFilterChanged(it.copy(showOnlyStudioAccess = checked)) },
                label = {
                    Text(
                        text = stringResource(R.string.servers_filter_studio_access),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                },
                colors = FilterChipDefaults.filterChipColors(
                    containerColor = PhantomColors.Deep,
                    selectedContainerColor = PhantomColors.PinkDim,
                    selectedLabelColor = PhantomColors.PinkLight,
                ),
            )
            FilterChip(
                checked = filter.showOnlyBlacklisted,
                onCheckedChange = { checked -> onFilterChanged(it.copy(showOnlyBlacklisted = checked)) },
                label = {
                    Text(
                        text = stringResource(R.string.servers_filter_blacklisted),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                },
                colors = FilterChipDefaults.filterChipColors(
                    containerColor = PhantomColors.Deep,
                    selectedContainerColor = PhantomColors.PinkDim,
                    selectedLabelColor = PhantomColors.PinkLight,
                ),
            )
        }
        Spacer(modifier = Modifier.height(8.dp))
        FlowRow(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            // minSpeedBps chip с DropdownMenu для выбора порога (единицы: байт/с, как в formatMbit)
            val speedChipChecked = filter.minSpeedBps != null
            val speedLabel = when (filter.minSpeedBps) {
                null -> stringResource(R.string.servers_filter_min_speed, 0)
                125_000L -> stringResource(R.string.servers_filter_min_speed_1mbit)
                625_000L -> stringResource(R.string.servers_filter_min_speed_5mbit)
                1_250_000L -> stringResource(R.string.servers_filter_min_speed_10mbit)
                6_250_000L -> stringResource(R.string.servers_filter_min_speed_50mbit)
                else -> stringResource(R.string.servers_filter_min_speed, filter.minSpeedBps)
            }
            FilterChip(
                checked = speedChipChecked,
                onCheckedChange = { checked ->
                    speedMenuOpen = checked
                    if (!checked) onFilterChanged(it.copy(minSpeedBps = null))
                },
                label = {
                    Text(
                        text = if (speedChipChecked) speedLabel else stringResource(R.string.servers_filter_min_speed, 0),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                },
                colors = FilterChipDefaults.filterChipColors(
                    containerColor = PhantomColors.Deep,
                    selectedContainerColor = PhantomColors.PinkDim,
                    selectedLabelColor = PhantomColors.PinkLight,
                ),
            )
            DropdownMenu(
                expanded = speedMenuOpen,
                onDismissRequest = { speedMenuOpen = false },
                containerColor = PhantomColors.Surface,
            ) {
                DropdownMenuItem(
                    text = { Text(stringResource(R.string.servers_filter_min_speed_off)) },
                    leadingIcon = { Icon(PhIcons.Close, null) },
                    onClick = {
                        speedMenuOpen = false
                        onFilterChanged(it.copy(minSpeedBps = null))
                    },
                )
                DropdownMenuItem(
                    text = { Text(stringResource(R.string.servers_filter_min_speed_1mbit)) },
                    leadingIcon = { Icon(PhIcons.Speed, null) },
                    onClick = {
                        speedMenuOpen = false
                        onFilterChanged(it.copy(minSpeedBps = 125_000L))
                    },
                )
                DropdownMenuItem(
                    text = { Text(stringResource(R.string.servers_filter_min_speed_5mbit)) },
                    leadingIcon = { Icon(PhIcons.Speed, null) },
                    onClick = {
                        speedMenuOpen = false
                        onFilterChanged(it.copy(minSpeedBps = 625_000L))
                    },
                )
                DropdownMenuItem(
                    text = { Text(stringResource(R.string.servers_filter_min_speed_10mbit)) },
                    leadingIcon = { Icon(PhIcons.Speed, null) },
                    onClick = {
                        speedMenuOpen = false
                        onFilterChanged(it.copy(minSpeedBps = 1_250_000L))
                    },
                )
                DropdownMenuItem(
                    text = { Text(stringResource(R.string.servers_filter_min_speed_50mbit)) },
                    leadingIcon = { Icon(PhIcons.Speed, null) },
                    onClick = {
                        speedMenuOpen = false
                        onFilterChanged(it.copy(minSpeedBps = 6_250_000L))
                    },
                )
            }
            // minFailCount chip с DropdownMenu для выбора порога неудач
            val failChipChecked = filter.minFailCount != null
            val failLabel = when (filter.minFailCount) {
                null -> stringResource(R.string.servers_filter_min_failures, 0)
                1 -> stringResource(R.string.servers_filter_min_failures_1)
                2 -> stringResource(R.string.servers_filter_min_failures_2)
                3 -> stringResource(R.string.servers_filter_min_failures_3)
                5 -> stringResource(R.string.servers_filter_min_failures_5)
                else -> stringResource(R.string.servers_filter_min_failures, filter.minFailCount)
            }
            FilterChip(
                checked = failChipChecked,
                onCheckedChange = { checked ->
                    failMenuOpen = checked
                    if (!checked) onFilterChanged(it.copy(minFailCount = null))
                },
                label = {
                    Text(
                        text = if (failChipChecked) failLabel else stringResource(R.string.servers_filter_min_failures, 0),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                },
                colors = FilterChipDefaults.filterChipColors(
                    containerColor = PhantomColors.Deep,
                    selectedContainerColor = PhantomColors.PinkDim,
                    selectedLabelColor = PhantomColors.PinkLight,
                ),
            )
            DropdownMenu(
                expanded = failMenuOpen,
                onDismissRequest = { failMenuOpen = false },
                containerColor = PhantomColors.Surface,
            ) {
                DropdownMenuItem(
                    text = { Text(stringResource(R.string.servers_filter_min_failures_off)) },
                    leadingIcon = { Icon(PhIcons.Close, null) },
                    onClick = {
                        failMenuOpen = false
                        onFilterChanged(it.copy(minFailCount = null))
                    },
                )
                DropdownMenuItem(
                    text = { Text(stringResource(R.string.servers_filter_min_failures_1)) },
                    leadingIcon = { Icon(PhIcons.FactCheck, null) },
                    onClick = {
                        failMenuOpen = false
                        onFilterChanged(it.copy(minFailCount = 1))
                    },
                )
                DropdownMenuItem(
                    text = { Text(stringResource(R.string.servers_filter_min_failures_2)) },
                    leadingIcon = { Icon(PhIcons.FactCheck, null) },
                    onClick = {
                        failMenuOpen = false
                        onFilterChanged(it.copy(minFailCount = 2))
                    },
                )
                DropdownMenuItem(
                    text = { Text(stringResource(R.string.servers_filter_min_failures_3)) },
                    leadingIcon = { Icon(PhIcons.FactCheck, null) },
                    onClick = {
                        failMenuOpen = false
                        onFilterChanged(it.copy(minFailCount = 3))
                    },
                )
                DropdownMenuItem(
                    text = { Text(stringResource(R.string.servers_filter_min_failures_5)) },
                    leadingIcon = { Icon(PhIcons.FactCheck, null) },
                    onClick = {
                        failMenuOpen = false
                        onFilterChanged(it.copy(minFailCount = 5))
                    },
                )
            }
        }
        Spacer(modifier = Modifier.height(8.dp))
        PhButton(
            text = stringResource(R.string.servers_filter_clear),
            kind = PhButtonKind.Text,
            icon = PhIcons.Close,
            onClick = onClear,
            modifier = Modifier.fillMaxWidth(),
        )
    }
}

/** Subscription tabs as a scrolling row of chips. Chip labels are capped in width and ellipsized:
 * subscription names can run to thousands of characters (spec 10.1), and the strip must stay one
 * line regardless. */
@Composable
private fun SubscriptionTabs(subs: List<SubscriptionEntity>, selected: Long, onSelect: (Long) -> Unit) {
    LazyRow(
        modifier = Modifier.fillMaxWidth(),
        contentPadding = PaddingValues(horizontal = 16.dp, vertical = 4.dp),
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        items(subs, key = { it.id }) { sub -> SubscriptionTab(text = sub.name, selected = sub.id == selected, onClick = { onSelect(sub.id) }) }
        item { SubscriptionTab(text = stringResource(R.string.servers_tab_manual), selected = selected == NO_SUBSCRIPTION_TAB, onClick = { onSelect(NO_SUBSCRIPTION_TAB) }) }
    }
}

@Composable
private fun SubscriptionTab(text: String, selected: Boolean, onClick: () -> Unit) {
    FilterChip(
        selected = selected,
        onClick = onClick,
        label = { Text(text = text, maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = Modifier.widthIn(max = 160.dp)) },
        colors = FilterChipDefaults.filterChipColors(
            containerColor = PhantomColors.Deep,
            selectedContainerColor = PhantomColors.PinkDim,
            selectedLabelColor = PhantomColors.PinkLight,
        ),
        border = FilterChipDefaults.filterChipBorder(
            enabled = true,
            selected = selected,
            borderColor = PhantomColors.Border,
            selectedBorderColor = Color.Transparent,
        ),
    )
}
