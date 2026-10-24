package app.phantom.mobile.ui.sync

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.SectionHeader
import app.phantom.mobile.ui.theme.BannerTone
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhTextField
import app.phantom.mobile.ui.theme.PhantomColors

/**
 * «Синхронизация по локальной сети»: обмен настройками с PHANTOM на другом телефоне или на
 * компьютере в той же сети. Ничего не уходит в интернет — устройства находят друг друга сами
 * широковещательными объявлениями, а данные идут напрямую по TCP.
 *
 * Код нужен в обе стороны: свой показывается здесь, чужой вводится ниже. Код никогда не
 * передаётся в объявлении, поэтому устройство, которого нет в списке, всё равно не сможет
 * ничего получить.
 */
@Composable
fun SyncScreen(
    nav: NavHostController,
    deps: AppDependencies,
    vm: SyncViewModel = viewModel(factory = SyncViewModel.factory(deps)),
) {
    val peers by vm.peers.collectAsStateWithLifecycle()
    val code by vm.pairingCode.collectAsStateWithLifecycle()
    val windowLeft by vm.windowSecondsLeft.collectAsStateWithLifecycle()
    val deviceName by vm.deviceName.collectAsStateWithLifecycle()
    val remoteCode by vm.remoteCode.collectAsStateWithLifecycle()
    val log by vm.log.collectAsStateWithLifecycle()
    val running by vm.running.collectAsStateWithLifecycle()

    var nameDraft by remember(deviceName) { mutableStateOf(deviceName) }
    var address by remember { mutableStateOf("") }
    var port by remember { mutableStateOf("") }

    PhScreen(title = stringResource(R.string.sync_title), onBack = { nav.popBackStack() }) {
        Column(
            modifier = Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Text(
                text = stringResource(R.string.sync_intro),
                style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )

            if (!running) {
                InfoBanner(text = stringResource(R.string.sync_not_running), tone = BannerTone.ERROR)
            }

            SectionHeader(text = stringResource(R.string.sync_this_device))
            PhCard {
                PhTextField(
                    value = nameDraft,
                    onValueChange = { nameDraft = it },
                    label = stringResource(R.string.sync_device_name),
                    supportingText = stringResource(R.string.sync_device_name_hint),
                )
                if (nameDraft.trim() != deviceName) {
                    Spacer(Modifier.height(8.dp))
                    PhButton(text = stringResource(R.string.sync_save_name), onClick = { vm.setName(nameDraft) }, kind = PhButtonKind.Tonal)
                }
                Spacer(Modifier.height(12.dp))
                Text(text = stringResource(R.string.sync_your_code), style = MaterialTheme.typography.labelLarge, color = PhantomColors.Gray)
                Text(
                    text = code,
                    style = MaterialTheme.typography.headlineMedium,
                    fontFamily = FontFamily.Monospace,
                    color = PhantomColors.White,
                )
                Spacer(Modifier.height(8.dp))
                if (windowLeft > 0) {
                    InfoBanner(
                        text = stringResource(R.string.sync_window_open, windowLeft),
                        tone = BannerTone.SUCCESS,
                    )
                } else {
                    Text(
                        text = stringResource(R.string.sync_code_hint),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                Spacer(Modifier.height(12.dp))
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    PhButton(
                        text = stringResource(R.string.sync_allow_two_minutes),
                        onClick = { vm.allowForTwoMinutes() },
                        kind = PhButtonKind.Outlined,
                    )
                    PhButton(
                        text = stringResource(R.string.sync_new_code),
                        onClick = { vm.regenerateCode() },
                        kind = PhButtonKind.Text,
                    )
                }
            }

            SectionHeader(text = stringResource(R.string.sync_remote_code))
            PhCard {
                PhTextField(
                    value = remoteCode,
                    onValueChange = { vm.setRemoteCode(it) },
                    label = stringResource(R.string.sync_remote_code_label),
                    keyboardType = KeyboardType.Number,
                    supportingText = stringResource(R.string.sync_remote_code_hint),
                )
            }

            SectionHeader(text = stringResource(R.string.sync_devices))
            if (peers.isEmpty()) {
                PhCard {
                    Text(
                        text = stringResource(R.string.sync_no_devices),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            } else {
                peers.forEach { peer ->
                    PhCard {
                        Text(text = peer.name, style = MaterialTheme.typography.titleMedium, color = PhantomColors.White, maxLines = 1)
                        Text(
                            text = "${peer.host}:${peer.port} · ${peer.platform}",
                            style = MaterialTheme.typography.bodySmall,
                            color = PhantomColors.Gray,
                            maxLines = 1,
                        )
                        Spacer(Modifier.height(8.dp))
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                            PhButton(
                                text = stringResource(R.string.sync_pull),
                                onClick = { vm.pull(peer.id) },
                                kind = PhButtonKind.Tonal,
                                enabled = remoteCode.isNotEmpty(),
                            )
                            PhButton(
                                text = stringResource(R.string.sync_push),
                                onClick = { vm.push(peer.id) },
                                kind = PhButtonKind.Outlined,
                                enabled = remoteCode.isNotEmpty(),
                            )
                        }
                    }
                }
            }

            SectionHeader(text = stringResource(R.string.sync_by_address))
            PhCard {
                PhTextField(value = address, onValueChange = { address = it }, label = stringResource(R.string.sync_address), placeholder = "192.168.1.5")
                Spacer(Modifier.height(8.dp))
                PhTextField(
                    value = port,
                    onValueChange = { port = it.filter { c -> c in '0'..'9' }.take(5) },
                    label = stringResource(R.string.sync_port),
                    placeholder = "45678",
                    keyboardType = KeyboardType.Number,
                    supportingText = stringResource(R.string.sync_address_hint),
                )
                Spacer(Modifier.height(8.dp))
                PhButton(
                    text = stringResource(R.string.sync_add_address),
                    onClick = { vm.addPeer(address, port) },
                    kind = PhButtonKind.Tonal,
                    enabled = address.isNotBlank() && port.isNotBlank(),
                )
            }

            if (log.isNotEmpty()) {
                SectionHeader(text = stringResource(R.string.sync_log))
                PhCard {
                    Text(
                        text = log.takeLast(12).joinToString("\n"),
                        style = MaterialTheme.typography.bodySmall,
                        fontFamily = FontFamily.Monospace,
                        color = PhantomColors.Gray,
                    )
                }
            }
            Spacer(Modifier.height(24.dp))
        }
    }
}
