package app.phantom.mobile.ui.home

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.nav.navigateToTab
import app.phantom.mobile.ui.common.LocalShowMessage
import app.phantom.mobile.ui.common.formatBps
import app.phantom.mobile.ui.theme.BannerTone
import app.phantom.mobile.ui.theme.ChevronIcon
import app.phantom.mobile.ui.theme.ConnectVisual
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhConnectButton
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhListGroup
import app.phantom.mobile.ui.theme.PhListItem
import app.phantom.mobile.ui.theme.PhSheet
import app.phantom.mobile.ui.theme.PhantomColors
import app.phantom.mobile.ui.theme.PhantomType
import app.phantom.mobile.ui.theme.SheetOption
import app.phantom.mobile.ui.theme.connectStateColor
import app.phantom.service.VpnState

/**
 * Главный экран (spec 10 p.1): одна большая кнопка подключения, под ней — понятная фраза о том, что
 * сейчас происходит, и две карточки: какой сервер и какой профиль маршрутизации будут использованы.
 * Пока подключено — живая скорость и пинг.
 */
@Composable
fun HomeScreen(
    nav: NavHostController,
    deps: AppDependencies,
    onConnect: () -> Unit,
    onDisconnect: () -> Unit,
    vm: HomeViewModel = viewModel(factory = HomeViewModel.factory(deps)),
) {
    val state by vm.state.collectAsStateWithLifecycle()
    val ui by vm.ui.collectAsStateWithLifecycle()
    val traffic by vm.traffic.collectAsStateWithLifecycle()
    val routeProfiles by vm.routeProfiles.collectAsStateWithLifecycle()
    var routeSheetOpen by remember { mutableStateOf(false) }
    val showMessage = LocalShowMessage.current
    val pickServerFirst = stringResource(R.string.home_pick_server_first)

    val visual = when (state) {
        VpnState.Stopped -> ConnectVisual.OFF
        VpnState.Starting -> ConnectVisual.CONNECTING
        is VpnState.Running -> ConnectVisual.ON
        is VpnState.Failed -> ConnectVisual.ERROR
    }
    val statusTitle = when (visual) {
        ConnectVisual.OFF -> stringResource(R.string.home_status_off)
        ConnectVisual.CONNECTING -> stringResource(R.string.home_status_connecting)
        ConnectVisual.ON -> stringResource(R.string.home_status_on)
        ConnectVisual.ERROR -> stringResource(R.string.home_status_error)
    }
    val statusHint = when (val s = state) {
        VpnState.Stopped -> stringResource(R.string.home_hint_off)
        VpnState.Starting -> stringResource(R.string.home_hint_connecting)
        is VpnState.Running -> stringResource(R.string.home_hint_on)
        is VpnState.Failed -> s.message.ifBlank { stringResource(R.string.home_hint_error) }
    }

    val onToggle: () -> Unit = {
        when (state) {
            VpnState.Stopped, is VpnState.Failed -> if (ui.hasSelection || !ui.loaded) {
                onConnect()
            } else {
                // Nothing to connect to yet: take the user to where they pick one instead of
                // starting a service that has no server to run.
                showMessage(pickServerFirst)
                nav.navigateToTab(Routes.SERVERS)
            }
            is VpnState.Running -> onDisconnect()
            VpnState.Starting -> {}
        }
    }

    Column(
        modifier = Modifier
            .fillMaxSize()
            .statusBarsPadding()
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 16.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Row(modifier = Modifier.fillMaxWidth().padding(top = 12.dp), verticalAlignment = Alignment.CenterVertically) {
            Text(text = stringResource(R.string.app_name), style = PhantomType.wordmark, color = PhantomColors.White)
            Spacer(Modifier.width(10.dp))
            // Brand mark to the right of the wordmark; decorative, the wordmark already names the app.
            Icon(
                painter = painterResource(R.drawable.ic_phantom_logo),
                contentDescription = null,
                tint = PhantomColors.White,
                modifier = Modifier.size(28.dp),
            )
        }

        Spacer(Modifier.height(24.dp))
        PhConnectButton(
            state = visual,
            onClick = onToggle,
            description = if (visual == ConnectVisual.ON) stringResource(R.string.home_action_disconnect) else stringResource(R.string.home_action_connect),
        )
        Spacer(Modifier.height(12.dp))
        Text(
            text = statusTitle,
            style = MaterialTheme.typography.headlineSmall,
            color = connectStateColor(visual),
        )
        Spacer(Modifier.height(6.dp))
        Text(
            text = statusHint,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.Center,
            maxLines = 3,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.padding(horizontal = 24.dp),
        )

        Spacer(Modifier.height(24.dp))
        if (visual == ConnectVisual.ON) {
            Row(modifier = Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                StatTile(
                    icon = PhIcons.Download,
                    label = stringResource(R.string.home_stat_down),
                    value = traffic?.let { formatBps(it.second) } ?: "—",
                    modifier = Modifier.weight(1f),
                )
                StatTile(
                    icon = PhIcons.Upload,
                    label = stringResource(R.string.home_stat_up),
                    value = traffic?.let { formatBps(it.first) } ?: "—",
                    modifier = Modifier.weight(1f),
                )
                StatTile(
                    icon = PhIcons.Ping,
                    label = stringResource(R.string.home_stat_ping),
                    value = ui.latencyMs?.let { stringResource(R.string.server_latency_ms, it) } ?: "—",
                    modifier = Modifier.weight(1f),
                )
            }
            Spacer(Modifier.height(12.dp))
        }

        if (ui.loaded && !ui.hasSelection) {
            InfoBanner(text = stringResource(R.string.home_no_server_banner), tone = BannerTone.WARNING)
            Spacer(Modifier.height(12.dp))
        }

        PhListGroup {
            PhListItem(
                title = ui.serverName ?: stringResource(R.string.home_server_none),
                subtitle = serverSubtitle(ui),
                icon = PhIcons.Servers,
                onClick = { nav.navigateToTab(Routes.SERVERS) },
                trailing = { ChevronIcon() },
            )
            PhListItem(
                title = ui.routeProfileName ?: stringResource(R.string.home_route_none),
                subtitle = stringResource(R.string.home_route_label),
                icon = PhIcons.Route,
                onClick = { routeSheetOpen = true },
                trailing = { ChevronIcon() },
            )
        }

        if (ui.loaded && !ui.hasSelection) {
            Spacer(Modifier.height(16.dp))
            PhButton(
                text = stringResource(R.string.home_add_subscription),
                icon = PhIcons.Add,
                kind = PhButtonKind.Tonal,
                onClick = { nav.navigate(Routes.IMPORT) },
                modifier = Modifier.fillMaxWidth(),
            )
        }
        Spacer(Modifier.height(24.dp))
    }

    if (routeSheetOpen) {
        PhSheet(
            onDismiss = { routeSheetOpen = false },
            title = stringResource(R.string.home_route_sheet_title),
            subtitle = stringResource(R.string.home_route_sheet_hint),
        ) {
            routeProfiles.forEach { profile ->
                SheetOption(
                    text = profile.name,
                    selected = profile.id == ui.routeProfileId,
                    onClick = {
                        vm.selectRoute(profile.id)
                        routeSheetOpen = false
                    },
                )
            }
            SheetOption(
                text = if (routeProfiles.isEmpty()) stringResource(R.string.home_route_create) else stringResource(R.string.home_route_manage),
                icon = if (routeProfiles.isEmpty()) PhIcons.Add else PhIcons.Tune,
                onClick = {
                    routeSheetOpen = false
                    nav.navigateToTab(Routes.ROUTE_PROFILES)
                },
            )
        }
    }
}

@Composable
private fun serverSubtitle(ui: HomeViewModel.UiState): String {
    if (ui.serverName == null) return stringResource(R.string.home_server_pick_hint)
    val parts = listOfNotNull(
        ui.exitCountry?.let { stringResource(R.string.home_server_exit, it) },
        ui.latencyMs?.let { stringResource(R.string.server_latency_ms, it) },
    )
    return if (parts.isEmpty()) stringResource(R.string.home_server_label) else parts.joinToString(" · ")
}

@Composable
private fun StatTile(icon: ImageVector, label: String, value: String, modifier: Modifier = Modifier) {
    PhCard(modifier = modifier) {
        Icon(imageVector = icon, contentDescription = null, tint = PhantomColors.Pink, modifier = Modifier.size(20.dp))
        Spacer(Modifier.height(8.dp))
        Text(text = value, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
        Text(text = label, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1)
    }
}
