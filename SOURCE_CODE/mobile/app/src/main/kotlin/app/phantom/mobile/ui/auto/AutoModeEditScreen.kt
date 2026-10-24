package app.phantom.mobile.ui.auto

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.InputChip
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
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.ui.common.LocalShowMessage
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.SectionHeader
import app.phantom.mobile.ui.common.TopBarAction
import app.phantom.mobile.ui.theme.BannerTone
import app.phantom.mobile.ui.theme.CheckRow
import app.phantom.mobile.ui.theme.ChevronIcon
import app.phantom.mobile.ui.theme.Choice
import app.phantom.mobile.ui.theme.ConfirmDialog
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhListGroup
import app.phantom.mobile.ui.theme.PhListItem
import app.phantom.mobile.ui.theme.PhSegmented
import app.phantom.mobile.ui.theme.PhSheet
import app.phantom.mobile.ui.theme.PhTextField
import kotlinx.coroutines.launch

@Composable
fun AutoModeEditScreen(
    nav: NavHostController,
    deps: AppDependencies,
    id: Long,
    vm: AutoViewModel = viewModel(factory = AutoViewModel.factory(deps, id)),
) {
    val edit by vm.edit.collectAsStateWithLifecycle()
    val subs by vm.subscriptionsList.collectAsStateWithLifecycle()
    val checksList by vm.checksList.collectAsStateWithLifecycle()
    val serversList by vm.serversList.collectAsStateWithLifecycle()
    val config = edit.config
    val clipboard = LocalClipboardManager.current
    val scope = rememberCoroutineScope()
    val showMessage = LocalShowMessage.current
    val msgShared = stringResource(R.string.auto_msg_shared)
    var serverPickerOpen by remember { mutableStateOf(false) }
    var confirmDelete by remember { mutableStateOf(false) }

    val includeError = vm.nameRegexError(config.nameInclude)
    val excludeError = vm.nameRegexError(config.nameExclude)
    val nameError = includeError ?: excludeError
    val speedSortWithoutThreshold = config.sortBy == "speed" && config.minDlMbps <= 0.0 && config.minUlMbps <= 0.0
    val noSources = config.sourceSubscriptionIds.isEmpty() && config.sourceServerKeys.isEmpty()

    PhScreen(
        title = if (id == 0L) stringResource(R.string.auto_new) else stringResource(R.string.auto_edit),
        onBack = { nav.popBackStack() },
        actions = {
            if (id != 0L) {
                TopBarAction(
                    icon = PhIcons.Share,
                    contentDescription = stringResource(R.string.auto_share),
                    onClick = { scope.launch { vm.exportText(id)?.let { clipboard.setText(AnnotatedString(it)); showMessage(msgShared) } } },
                )
                TopBarAction(icon = PhIcons.Delete, contentDescription = stringResource(R.string.auto_delete), onClick = { confirmDelete = true })
            }
        },
        bottomBar = {
            PhButton(
                text = stringResource(R.string.auto_save),
                enabled = nameError == null && config.name.isNotBlank(),
                modifier = Modifier.fillMaxWidth(),
                onClick = { vm.save { nav.popBackStack() } },
            )
        },
    ) {
        Column(modifier = Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp)) {
            Spacer(Modifier.height(8.dp))
            PhTextField(
                value = config.name,
                onValueChange = { vm.setConfig(config.copy(name = it)) },
                label = stringResource(R.string.auto_field_name),
                placeholder = stringResource(R.string.auto_field_name_placeholder),
            )

            // 1. Where candidates come from.
            SectionHeader(text = stringResource(R.string.auto_sources_kicker), description = stringResource(R.string.auto_sources_hint))
            PhListGroup {
                if (subs.isEmpty()) {
                    PhListItem(title = stringResource(R.string.auto_sources_no_subs), icon = PhIcons.Subscriptions)
                }
                subs.forEach { sub ->
                    val checked = sub.id in config.sourceSubscriptionIds
                    CheckRow(
                        title = sub.name,
                        checked = checked,
                        onCheckedChange = {
                            val ids = if (checked) config.sourceSubscriptionIds - sub.id else config.sourceSubscriptionIds + sub.id
                            vm.setConfig(config.copy(sourceSubscriptionIds = ids))
                        },
                    )
                }
                PhListItem(
                    title = stringResource(R.string.auto_pick_servers),
                    subtitle = stringResource(R.string.auto_sources_servers, config.sourceServerKeys.size),
                    icon = PhIcons.Servers,
                    onClick = { serverPickerOpen = true },
                    trailing = { ChevronIcon() },
                )
            }
            if (noSources) {
                Spacer(Modifier.height(8.dp))
                InfoBanner(text = stringResource(R.string.auto_sources_empty_warning), tone = BannerTone.WARNING)
            }

            // 2. Which of them qualify.
            SectionHeader(text = stringResource(R.string.auto_filters_kicker), description = stringResource(R.string.auto_filters_hint))
            PhTextField(
                value = config.nameInclude,
                onValueChange = { vm.setConfig(config.copy(nameInclude = it)) },
                label = stringResource(R.string.auto_field_name_include),
                placeholder = "NL|DE",
                supportingText = stringResource(R.string.auto_field_regex_hint),
                error = includeError?.let { stringResource(R.string.auto_regex_invalid, it) },
            )
            Spacer(Modifier.height(4.dp))
            PhTextField(
                value = config.nameExclude,
                onValueChange = { vm.setConfig(config.copy(nameExclude = it)) },
                label = stringResource(R.string.auto_field_name_exclude),
                placeholder = "test|backup",
                error = excludeError?.let { stringResource(R.string.auto_regex_invalid, it) },
            )
            Spacer(Modifier.height(4.dp))
            IntField(
                value = config.maxLatencyMs,
                onChange = { vm.setConfig(config.copy(maxLatencyMs = it)) },
                label = stringResource(R.string.auto_field_max_latency),
                hint = stringResource(R.string.auto_field_zero_off),
            )
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                DoubleField(
                    value = config.minDlMbps,
                    onChange = { vm.setConfig(config.copy(minDlMbps = it)) },
                    label = stringResource(R.string.auto_field_min_dl),
                    modifier = Modifier.weight(1f),
                )
                DoubleField(
                    value = config.minUlMbps,
                    onChange = { vm.setConfig(config.copy(minUlMbps = it)) },
                    label = stringResource(R.string.auto_field_min_ul),
                    modifier = Modifier.weight(1f),
                )
            }

            SectionHeader(text = stringResource(R.string.auto_checks_kicker), description = stringResource(R.string.auto_checks_hint))
            PhListGroup {
                if (checksList.isEmpty()) {
                    PhListItem(title = stringResource(R.string.auto_checks_none), icon = PhIcons.FactCheck)
                }
                checksList.forEach { check ->
                    val checked = check.id in config.requiredCheckIds
                    CheckRow(
                        title = check.name,
                        checked = checked,
                        onCheckedChange = {
                            val ids = if (checked) config.requiredCheckIds - check.id else config.requiredCheckIds + check.id
                            vm.setConfig(config.copy(requiredCheckIds = ids))
                        },
                    )
                }
            }

            SectionHeader(text = stringResource(R.string.auto_exit_countries_kicker), description = stringResource(R.string.auto_exit_countries_hint))
            ExitCountryChips(countries = config.excludeExitCountries, onChange = { vm.setConfig(config.copy(excludeExitCountries = it)) })

            // 3. How the best one is picked and kept.
            SectionHeader(text = stringResource(R.string.auto_sort_kicker), description = stringResource(R.string.auto_sort_hint))
            PhSegmented(
                choices = listOf(Choice("latency", stringResource(R.string.auto_sort_latency)), Choice("speed", stringResource(R.string.auto_sort_speed))),
                selected = config.sortBy,
                onSelect = { vm.setConfig(config.copy(sortBy = it)) },
            )
            if (speedSortWithoutThreshold) {
                Spacer(Modifier.height(8.dp))
                InfoBanner(text = stringResource(R.string.auto_speed_sort_warning), tone = BannerTone.WARNING)
            }
            Spacer(Modifier.height(8.dp))
            IntField(
                value = config.speedTopN,
                onChange = { vm.setConfig(config.copy(speedTopN = it)) },
                label = stringResource(R.string.auto_field_speed_top_n),
                hint = stringResource(R.string.auto_field_speed_top_n_hint),
            )

            SectionHeader(text = stringResource(R.string.auto_timing_kicker), description = stringResource(R.string.auto_timing_hint))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                IntField(
                    value = config.recheckMinutes,
                    onChange = { vm.setConfig(config.copy(recheckMinutes = it)) },
                    label = stringResource(R.string.auto_field_recheck_minutes),
                    modifier = Modifier.weight(1f),
                )
                IntField(
                    value = config.reselectMinutes,
                    onChange = { vm.setConfig(config.copy(reselectMinutes = it)) },
                    label = stringResource(R.string.auto_field_reselect_minutes),
                    modifier = Modifier.weight(1f),
                )
            }
            IntField(
                value = config.failuresToSwitch,
                onChange = { vm.setConfig(config.copy(failuresToSwitch = it)) },
                label = stringResource(R.string.auto_field_failures_to_switch),
                hint = stringResource(R.string.auto_field_failures_hint),
            )
            Spacer(Modifier.height(24.dp))
        }
    }

    if (serverPickerOpen) {
        var query by remember { mutableStateOf("") }
        PhSheet(
            onDismiss = { serverPickerOpen = false },
            title = stringResource(R.string.auto_pick_servers),
            subtitle = stringResource(R.string.auto_pick_servers_hint),
        ) {
            if (serversList.size > 8) {
                PhTextField(
                    value = query,
                    onValueChange = { query = it },
                    label = stringResource(R.string.common_search),
                    modifier = Modifier.padding(horizontal = 24.dp),
                    trailingIcon = { Icon(PhIcons.Search, contentDescription = null) },
                )
            }
            LazyColumn(modifier = Modifier.heightIn(max = 480.dp)) {
                items(serversList.filter { query.isBlank() || it.name.contains(query, ignoreCase = true) }, key = { it.id }) { server ->
                    val checked = server.identityKey in config.sourceServerKeys
                    CheckRow(
                        title = server.name,
                        subtitle = server.spec.protocol,
                        checked = checked,
                        onCheckedChange = {
                            val keys = if (checked) config.sourceServerKeys - server.identityKey else config.sourceServerKeys + server.identityKey
                            vm.setConfig(config.copy(sourceServerKeys = keys))
                        },
                    )
                }
            }
            PhButton(
                text = stringResource(R.string.route_apps_done),
                onClick = { serverPickerOpen = false },
                modifier = Modifier.fillMaxWidth().padding(horizontal = 24.dp, vertical = 8.dp),
            )
        }
    }

    if (confirmDelete) {
        ConfirmDialog(
            title = stringResource(R.string.auto_delete_title),
            text = stringResource(R.string.auto_delete_text, config.name),
            confirmText = stringResource(R.string.common_delete),
            onConfirm = { vm.delete(id); nav.popBackStack() },
            onDismiss = { confirmDelete = false },
        )
    }
}

/** Wraps a numeric [PhTextField] so a transient empty/partial edit (clearing the field to retype
 * it) isn't fought by the committed value snapping straight back (minor review finding): the
 * local [draft] only resets from [value] when [value] itself changes from the outside — a failed
 * parse never calls [onChange], so the key stays put and the user's in-progress text (including
 * empty) survives until they finish typing a valid number. */
@Composable
private fun IntField(value: Int, onChange: (Int) -> Unit, label: String, modifier: Modifier = Modifier, hint: String? = null) {
    var draft by remember(value) { mutableStateOf(value.toString()) }
    PhTextField(
        value = draft,
        onValueChange = { v -> draft = v; v.toIntOrNull()?.let(onChange) },
        label = label,
        modifier = modifier,
        supportingText = hint,
        keyboardType = KeyboardType.Number,
    )
}

@Composable
private fun DoubleField(value: Double, onChange: (Double) -> Unit, label: String, modifier: Modifier = Modifier) {
    var draft by remember(value) { mutableStateOf(value.toString()) }
    PhTextField(
        value = draft,
        onValueChange = { v -> draft = v; v.replace(',', '.').toDoubleOrNull()?.let(onChange) },
        label = label,
        modifier = modifier,
        keyboardType = KeyboardType.Decimal,
    )
}

@Composable
private fun ExitCountryChips(countries: List<String>, onChange: (List<String>) -> Unit) {
    var draft by remember { mutableStateOf("") }
    Column {
        if (countries.isNotEmpty()) {
            FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                countries.forEach { c ->
                    InputChip(
                        selected = false,
                        onClick = { onChange(countries - c) },
                        label = { Text(c) },
                        trailingIcon = { Icon(PhIcons.Close, contentDescription = stringResource(R.string.common_remove), modifier = Modifier.size(18.dp)) },
                    )
                }
            }
            Spacer(Modifier.height(8.dp))
        }
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            PhTextField(
                value = draft,
                onValueChange = { draft = it.uppercase().filter { ch -> ch.isLetter() }.take(2) },
                label = stringResource(R.string.auto_exit_country_add),
                placeholder = "RU",
                modifier = Modifier.weight(1f),
            )
            PhButton(
                text = stringResource(R.string.common_add),
                kind = PhButtonKind.Tonal,
                enabled = draft.length == 2 && draft !in countries,
                onClick = {
                    onChange(countries + draft)
                    draft = ""
                },
            )
        }
    }
}
