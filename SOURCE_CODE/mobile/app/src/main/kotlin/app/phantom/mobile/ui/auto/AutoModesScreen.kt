package app.phantom.mobile.ui.auto

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExtendedFloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.data.entity.AutoModeEntity
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.ui.common.LocalShowMessage
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.TopBarAction
import app.phantom.mobile.ui.theme.BadgeTone
import app.phantom.mobile.ui.theme.BannerTone
import app.phantom.mobile.ui.theme.ConfirmDialog
import app.phantom.mobile.ui.theme.EmptyState
import app.phantom.mobile.ui.theme.IconTile
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhBadge
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhantomColors
import app.phantom.service.VpnState
import kotlinx.coroutines.launch

/** Auto modes list (spec 10 p.6). Each card says what the mode is doing and has the one action
 * that matters right now (start or stop) as a real button; status, editing, sharing and deleting
 * sit behind it — the card itself opens the status screen. */
@Composable
fun AutoModesScreen(
    nav: NavHostController,
    deps: AppDependencies,
    onStartAuto: (Long) -> Unit,
    onDisconnect: () -> Unit,
    vm: AutoViewModel = viewModel(factory = AutoViewModel.factory(deps)),
) {
    val modes by vm.modes.collectAsStateWithLifecycle()
    val vpnState by vm.vpnState.collectAsStateWithLifecycle()
    val clipboard = LocalClipboardManager.current
    val scope = rememberCoroutineScope()
    val showMessage = LocalShowMessage.current
    var importError by remember { mutableStateOf<String?>(null) }
    var deleting by remember { mutableStateOf<AutoModeEntity?>(null) }
    val msgImported = stringResource(R.string.auto_msg_imported)
    val msgShared = stringResource(R.string.auto_msg_shared)
    val msgClipboardEmpty = stringResource(R.string.import_clipboard_empty)

    val runningAutoId = (vpnState as? VpnState.Running)?.autoModeId
    val importFromClipboard: () -> Unit = {
        val text = clipboard.getText()?.text
        if (text.isNullOrBlank()) {
            showMessage(msgClipboardEmpty)
        } else {
            vm.importFromText(text, onImported = { importError = null; showMessage(msgImported) }, onError = { importError = it })
        }
    }

    PhScreen(
        title = stringResource(R.string.auto_title),
        onBack = { nav.popBackStack() },
        actions = { TopBarAction(icon = PhIcons.Paste, contentDescription = stringResource(R.string.auto_import_clipboard), onClick = importFromClipboard) },
        floatingActionButton = {
            if (modes.isNotEmpty()) {
                ExtendedFloatingActionButton(
                    onClick = { nav.navigate(Routes.autoModeEdit(0L)) },
                    icon = { Icon(PhIcons.Add, contentDescription = null) },
                    text = { Text(stringResource(R.string.auto_add)) },
                )
            }
        },
    ) {
        importError?.let {
            InfoBanner(text = stringResource(R.string.auto_import_error, it), tone = BannerTone.ERROR, maxLines = 3, modifier = Modifier.padding(horizontal = 16.dp, vertical = 4.dp))
        }
        if (modes.isEmpty()) {
            EmptyState(
                icon = PhIcons.Bolt,
                title = stringResource(R.string.auto_empty_title),
                message = stringResource(R.string.auto_about),
                actionText = stringResource(R.string.auto_add),
                onAction = { nav.navigate(Routes.autoModeEdit(0L)) },
                secondaryText = stringResource(R.string.auto_import_clipboard),
                onSecondary = importFromClipboard,
            )
        } else {
            LazyColumn(
                modifier = Modifier.weight(1f).fillMaxWidth(),
                contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 4.dp, bottom = 96.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                item { InfoBanner(text = stringResource(R.string.auto_about)) }
                items(modes, key = { it.id }) { entity ->
                    AutoModeCard(
                        entity = entity,
                        running = entity.id == runningAutoId,
                        onOpen = { nav.navigate(Routes.autoStatus(entity.id)) },
                        onStart = { onStartAuto(entity.id) },
                        onStop = onDisconnect,
                        onEdit = { nav.navigate(Routes.autoModeEdit(entity.id)) },
                        onShare = {
                            scope.launch {
                                vm.exportText(entity.id)?.let { clipboard.setText(AnnotatedString(it)); showMessage(msgShared) }
                            }
                        },
                        onDelete = { deleting = entity },
                    )
                }
            }
        }
    }

    deleting?.let { entity ->
        ConfirmDialog(
            title = stringResource(R.string.auto_delete_title),
            text = stringResource(R.string.auto_delete_text, entity.mode.name),
            confirmText = stringResource(R.string.common_delete),
            onConfirm = { vm.delete(entity.id) },
            onDismiss = { deleting = null },
        )
    }
}

@Composable
private fun AutoModeCard(
    entity: AutoModeEntity,
    running: Boolean,
    onOpen: () -> Unit,
    onStart: () -> Unit,
    onStop: () -> Unit,
    onEdit: () -> Unit,
    onShare: () -> Unit,
    onDelete: () -> Unit,
) {
    var menuOpen by remember { mutableStateOf(false) }
    PhCard(onClick = onOpen, selected = running, contentPadding = PaddingValues(start = 16.dp, top = 12.dp, bottom = 12.dp, end = 4.dp)) {
        Row(modifier = Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            IconTile(icon = PhIcons.Bolt, tint = if (running) PhantomColors.GreenLive else PhantomColors.Pink)
            Spacer(Modifier.width(14.dp))
            Text(
                text = entity.mode.name,
                style = MaterialTheme.typography.titleMedium,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f),
            )
            if (running) PhBadge(text = stringResource(R.string.auto_running), tone = BadgeTone.OK)
            Box {
                IconButton(onClick = { menuOpen = true }) {
                    Icon(PhIcons.MoreVert, contentDescription = stringResource(R.string.common_more), tint = PhantomColors.Gray)
                }
                DropdownMenu(expanded = menuOpen, onDismissRequest = { menuOpen = false }, containerColor = PhantomColors.Surface) {
                    DropdownMenuItem(text = { Text(stringResource(R.string.auto_edit_action)) }, leadingIcon = { Icon(PhIcons.Edit, null) }, onClick = { menuOpen = false; onEdit() })
                    DropdownMenuItem(text = { Text(stringResource(R.string.auto_share)) }, leadingIcon = { Icon(PhIcons.Share, null) }, onClick = { menuOpen = false; onShare() })
                    DropdownMenuItem(
                        text = { Text(stringResource(R.string.common_delete), color = PhantomColors.Red) },
                        leadingIcon = { Icon(PhIcons.Delete, null, tint = PhantomColors.Red) },
                        onClick = { menuOpen = false; onDelete() },
                    )
                }
            }
        }
        Spacer(Modifier.height(10.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            if (running) {
                PhButton(text = stringResource(R.string.auto_stop), kind = PhButtonKind.Outlined, icon = PhIcons.Stop, onClick = onStop)
            } else {
                PhButton(text = stringResource(R.string.auto_start), kind = PhButtonKind.Tonal, icon = PhIcons.Play, onClick = onStart)
            }
            PhButton(text = stringResource(R.string.auto_status), kind = PhButtonKind.Text, onClick = onOpen)
        }
    }
}
