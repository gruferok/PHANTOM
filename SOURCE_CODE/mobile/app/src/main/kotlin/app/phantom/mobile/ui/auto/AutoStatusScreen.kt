package app.phantom.mobile.ui.auto

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.auto.AutoState
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.ui.common.LocalShowMessage
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.SectionHeader
import app.phantom.mobile.ui.common.TopBarAction
import app.phantom.mobile.ui.common.ellipsized
import app.phantom.mobile.ui.theme.EmptyState
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhListGroup
import app.phantom.mobile.ui.theme.PhListItem
import app.phantom.mobile.ui.theme.PhantomColors
import app.phantom.service.VpnState

/** Live status of one auto mode (spec 6.3, spec 10 p.6): current server, reserve, the rejected
 * table with reasons, next recheck/reselect, «пересобрать сейчас». Empty/idle whenever this mode
 * isn't the one actually driving the VPN right now — [AutoViewModel.autoState] already only
 * follows the matching [app.phantom.auto.AutoRuntime]. */
@Composable
fun AutoStatusScreen(
    nav: NavHostController,
    deps: AppDependencies,
    id: Long,
    onStartAuto: (Long) -> Unit,
    onDisconnect: () -> Unit,
    vm: AutoViewModel = viewModel(factory = AutoViewModel.factory(deps, id)),
) {
    val edit by vm.edit.collectAsStateWithLifecycle()
    val autoState by vm.autoState.collectAsStateWithLifecycle()
    val vpnState by vm.vpnState.collectAsStateWithLifecycle()
    val servers by vm.serversList.collectAsStateWithLifecycle()
    val byId = servers.associateBy { it.id }
    val running = (vpnState as? VpnState.Running)?.autoModeId == id
    val showMessage = LocalShowMessage.current
    val msgReselect = stringResource(R.string.auto_msg_reselecting)

    fun name(serverId: Long): String = byId[serverId]?.name?.ellipsized(80) ?: serverId.toString()

    PhScreen(
        title = edit.config.name.ifBlank { stringResource(R.string.auto_title) },
        onBack = { nav.popBackStack() },
        actions = { TopBarAction(icon = PhIcons.Edit, contentDescription = stringResource(R.string.auto_edit_action), onClick = { nav.navigate(Routes.autoModeEdit(id)) }) },
        bottomBar = {
            if (running) {
                PhButton(
                    text = stringResource(R.string.auto_reselect_now),
                    kind = PhButtonKind.Tonal,
                    icon = PhIcons.Sync,
                    onClick = { vm.reselectNow(); showMessage(msgReselect) },
                    modifier = Modifier.weight(1f),
                )
                Spacer(Modifier.width(8.dp))
                PhButton(text = stringResource(R.string.auto_stop), kind = PhButtonKind.Outlined, icon = PhIcons.Stop, onClick = onDisconnect)
            } else {
                PhButton(text = stringResource(R.string.auto_start), icon = PhIcons.Play, onClick = { onStartAuto(id) }, modifier = Modifier.fillMaxWidth())
            }
        },
    ) {
        if (!running) {
            EmptyState(
                icon = PhIcons.Bolt,
                title = stringResource(R.string.auto_status_not_running),
                message = stringResource(R.string.auto_status_not_running_hint),
            )
        } else {
            RunningStatus(autoState = autoState, name = ::name)
        }
    }
}

@Composable
private fun ColumnScope.RunningStatus(autoState: AutoState?, name: (Long) -> String) {
    val state = autoState
    val rejected = state?.rejected.orEmpty().toList()
    LazyColumn(
        modifier = Modifier.weight(1f).fillMaxWidth(),
        contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 4.dp, bottom = 24.dp),
    ) {
        item {
            PhListGroup {
                PhListItem(
                    title = state?.current?.let(name) ?: stringResource(R.string.auto_status_searching),
                    subtitle = stringResource(R.string.auto_status_current),
                    icon = PhIcons.Servers,
                    iconTint = PhantomColors.GreenLive,
                )
            }
            Spacer(Modifier.height(10.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                CountdownTile(label = stringResource(R.string.auto_status_next_recheck), value = formatCountdown(state?.nextRecheckAt), modifier = Modifier.weight(1f))
                CountdownTile(label = stringResource(R.string.auto_status_next_reselect), value = formatCountdown(state?.nextReselectAt), modifier = Modifier.weight(1f))
            }

            if (!state?.reserve.isNullOrEmpty()) {
                SectionHeader(text = stringResource(R.string.auto_status_reserve), description = stringResource(R.string.auto_status_reserve_hint))
                PhListGroup {
                    state!!.reserve.forEach { serverId -> PhListItem(title = name(serverId), icon = PhIcons.Servers) }
                }
            }

            if (rejected.isNotEmpty()) {
                SectionHeader(
                    text = pluralStringResource(R.plurals.auto_status_rejected_count, rejected.size, rejected.size),
                    description = stringResource(R.string.auto_status_rejected_hint),
                )
            }
        }
        items(rejected, key = { it.first }) { (serverId, reason) ->
            PhCard {
                Text(text = name(serverId), style = MaterialTheme.typography.bodyLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(text = rejectReasonText(reason), style = MaterialTheme.typography.bodySmall, color = PhantomColors.Red, maxLines = 2, overflow = TextOverflow.Ellipsis)
            }
            Spacer(Modifier.height(8.dp))
        }
    }
}

@Composable
private fun CountdownTile(label: String, value: String, modifier: Modifier = Modifier) {
    PhCard(modifier = modifier) {
        Text(text = value, style = MaterialTheme.typography.titleLarge)
        Text(text = label, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

@Composable
private fun formatCountdown(atMillis: Long?): String {
    if (atMillis == null) return stringResource(R.string.auto_countdown_unknown)
    val minutes = ((atMillis - System.currentTimeMillis()) / 60_000).coerceAtLeast(0)
    return if (minutes == 0L) stringResource(R.string.auto_countdown_soon) else stringResource(R.string.auto_countdown_minutes, minutes)
}
