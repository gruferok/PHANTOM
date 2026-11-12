package app.phantom.mobile.ui.settings

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.core.phantomcore.Phantomcore
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.ui.common.LocalShowMessage
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.SectionHeader
import app.phantom.mobile.ui.theme.ChevronIcon
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhListGroup
import app.phantom.mobile.ui.theme.PhListItem
import app.phantom.mobile.ui.theme.PhSheet
import app.phantom.mobile.ui.theme.PhantomColors
import app.phantom.mobile.ui.theme.SheetOption
import app.phantom.mobile.ui.theme.SwitchRow
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

@Composable
fun SettingsScreen(
    nav: NavHostController,
    deps: AppDependencies,
    vm: SettingsViewModel = viewModel(factory = SettingsViewModel.factory(deps)),
) {
    val testUrl by vm.testUrl.collectAsStateWithLifecycle()
    val remoteDns by vm.remoteDns.collectAsStateWithLifecycle()
    val mtu by vm.mtu.collectAsStateWithLifecycle()
    val ipv6 by vm.ipv6.collectAsStateWithLifecycle()
    val watchdog by vm.manualWatchdog.collectAsStateWithLifecycle()
    val watchdogChecks by vm.watchdogChecks.collectAsStateWithLifecycle()

    var licensesOpen by remember { mutableStateOf(false) }
    var watchdogCheckPickerOpen by remember { mutableStateOf(false) }

    val context = LocalContext.current
    val clipboard = LocalClipboardManager.current
    val showMessage = LocalShowMessage.current
    val msgCopied = stringResource(R.string.settings_msg_copied)
    val hwid by produceState(initialValue = "") { value = vm.installHwid() }
    val coreVersion = remember { runCatching { Phantomcore.version() }.getOrDefault("—") }
    val watchdogCheckName = watchdogChecks.firstOrNull { it.id == watchdog.checkId }?.name

    PhScreen(title = stringResource(R.string.settings_title), onBack = { nav.popBackStack() }) {
        Column(modifier = Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp)) {
            SectionHeader(text = stringResource(R.string.settings_network_kicker), description = stringResource(R.string.settings_network_hint))
            ApplyableField(
                label = stringResource(R.string.settings_test_url),
                committed = testUrl,
                onApply = { vm.setTestUrl(it) },
                supportingText = stringResource(R.string.settings_test_url_hint),
            )
            Spacer(Modifier.height(8.dp))
            ApplyableField(
                label = stringResource(R.string.settings_remote_dns),
                committed = remoteDns,
                onApply = { vm.setRemoteDns(it) },
                placeholder = "https://dns.google/dns-query",
                isValid = SettingsViewModel::isValidRemoteDns,
                supportingText = stringResource(R.string.settings_remote_dns_hint),
            )
            Spacer(Modifier.height(8.dp))
            ApplyableField(
                label = stringResource(R.string.settings_mtu),
                committed = mtu.toString(),
                onApply = { it.toIntOrNull()?.let(vm::setMtu) },
                placeholder = "576-9000",
                digitsOnly = true,
                isValid = { it.toIntOrNull()?.let { v -> v in 576..9000 } ?: false },
                supportingText = stringResource(R.string.settings_mtu_hint),
            )
            Spacer(Modifier.height(8.dp))
            PhListGroup {
                SwitchRow(
                    title = stringResource(R.string.settings_ipv6),
                    subtitle = stringResource(R.string.settings_ipv6_hint),
                    checked = ipv6,
                    onCheckedChange = { vm.setIpv6(it) },
                )
            }

            SectionHeader(text = stringResource(R.string.settings_watchdog_kicker), description = stringResource(R.string.settings_watchdog_hint))
            PhListGroup {
                SwitchRow(
                    title = stringResource(R.string.settings_watchdog_switch),
                    checked = watchdog.enabled,
                    onCheckedChange = { vm.setManualWatchdog(watchdog.copy(enabled = it)) },
                )
                if (watchdog.enabled) {
                    PhListItem(
                        title = watchdogCheckName ?: stringResource(R.string.settings_watchdog_check_none),
                        subtitle = stringResource(R.string.settings_watchdog_check),
                        onClick = { watchdogCheckPickerOpen = true },
                        trailing = { ChevronIcon() },
                    )
                }
            }
            if (watchdog.enabled) {
                Spacer(Modifier.height(8.dp))
                ApplyableField(
                    label = stringResource(R.string.settings_watchdog_interval),
                    committed = watchdog.intervalMin.toString(),
                    onApply = { it.toIntOrNull()?.let { v -> vm.setManualWatchdog(watchdog.copy(intervalMin = v)) } },
                    digitsOnly = true,
                    isValid = { it.toIntOrNull()?.let { v -> v > 0 } ?: false },
                )
            }

            SectionHeader(text = stringResource(R.string.settings_about_kicker))
            PhListGroup {
                PhListItem(
                    title = hwid.ifEmpty { "—" },
                    subtitle = stringResource(R.string.settings_hwid),
                    icon = PhIcons.Fingerprint,
                    onClick = { clipboard.setText(AnnotatedString(hwid)); showMessage(msgCopied) },
                    trailing = { Icon(PhIcons.Copy, contentDescription = stringResource(R.string.common_copy), tint = PhantomColors.Gray) },
                )
                PhListItem(title = coreVersion, subtitle = stringResource(R.string.settings_core_version), icon = PhIcons.Info)
                PhListItem(
                    title = stringResource(R.string.settings_log),
                    icon = PhIcons.Article,
                    onClick = { nav.navigate(Routes.LOG) },
                    trailing = { ChevronIcon() },
                )
                PhListItem(
                    title = stringResource(R.string.settings_font_licenses),
                    icon = PhIcons.Article,
                    onClick = { licensesOpen = true },
                    trailing = { ChevronIcon() },
                )
            }
            Spacer(Modifier.height(24.dp))
        }
    }

    if (watchdogCheckPickerOpen) {
        PhSheet(
            onDismiss = { watchdogCheckPickerOpen = false },
            title = stringResource(R.string.settings_watchdog_check),
            subtitle = if (watchdogChecks.isEmpty()) stringResource(R.string.settings_watchdog_no_checks) else null,
        ) {
            watchdogChecks.forEach { check ->
                SheetOption(
                    text = check.name,
                    selected = check.id == watchdog.checkId,
                    onClick = { vm.setManualWatchdog(watchdog.copy(checkId = check.id)); watchdogCheckPickerOpen = false },
                )
            }
            if (watchdogChecks.isEmpty()) {
                SheetOption(
                    text = stringResource(R.string.settings_watchdog_create_check),
                    icon = PhIcons.Add,
                    onClick = { watchdogCheckPickerOpen = false; nav.navigate(Routes.CHECKS) },
                )
            }
        }
    }

    if (licensesOpen) {
        val licenseText by produceState(initialValue = "") {
            value = withContext(Dispatchers.IO) {
                listOf("licenses/OFL-IBMPlexMono.txt", "licenses/OFL-BebasNeue.txt").joinToString("\n\n---\n\n") { path ->
                    runCatching { context.assets.open(path).bufferedReader().use { it.readText() } }.getOrDefault("")
                }
            }
        }
        PhSheet(onDismiss = { licensesOpen = false }, title = stringResource(R.string.settings_font_licenses)) {
            Column(modifier = Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 24.dp)) {
                Text(text = licenseText, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}
