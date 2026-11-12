package app.phantom.mobile.ui.checks

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.coreapi.CheckRuleSpec
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.ui.common.PairListEditor
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.SectionHeader
import app.phantom.mobile.ui.common.TopBarAction
import app.phantom.mobile.ui.common.matchLabel
import app.phantom.mobile.ui.common.methodLabel
import app.phantom.mobile.ui.common.verdictLabel
import app.phantom.mobile.ui.common.verdictTone
import app.phantom.mobile.ui.theme.BannerTone
import app.phantom.mobile.ui.theme.Choice
import app.phantom.mobile.ui.theme.ConfirmDialog
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhBadge
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhChoiceChips
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhSegmented
import app.phantom.mobile.ui.theme.PhSheet
import app.phantom.mobile.ui.theme.PhTextField
import app.phantom.mobile.ui.theme.PhantomColors
import app.phantom.mobile.ui.theme.PhantomType
import app.phantom.mobile.ui.theme.SheetOption
import app.phantom.mobile.ui.theme.badgeColor

private val Verdicts = listOf("ok", "region_blocked", "unreachable", "unknown")
private val Matches = listOf("body_contains", "status_equals", "header_contains")

@Composable
fun CheckEditScreen(
    nav: NavHostController,
    deps: AppDependencies,
    id: Long,
    vm: ChecksViewModel = viewModel(factory = ChecksViewModel.factory(deps)),
) {
    var name by remember(id) { mutableStateOf("") }
    var url by remember(id) { mutableStateOf("") }
    var method by remember(id) { mutableStateOf("GET") }
    var body by remember(id) { mutableStateOf("") }
    var headers by remember(id) { mutableStateOf(listOf<Pair<String, String>>()) }
    var rules by remember(id) { mutableStateOf(listOf<CheckRuleSpec>()) }
    var defaultVerdict by remember(id) { mutableStateOf("unknown") }
    var timeoutMs by remember(id) { mutableStateOf("8000") }
    var authSapisid by remember(id) { mutableStateOf("") }
    var authOrigin by remember(id) { mutableStateOf("") }
    var advancedOpen by remember { mutableStateOf(false) }
    var testServerPickerOpen by remember { mutableStateOf(false) }
    var testSheetOpen by remember { mutableStateOf(false) }
    var confirmDelete by remember { mutableStateOf(false) }

    val servers by vm.serversList.collectAsStateWithLifecycle()
    val test by vm.test.collectAsStateWithLifecycle()

    LaunchedEffect(id) {
        if (id != 0L) {
            vm.get(id)?.let { c ->
                name = c.name; url = c.url; method = c.method; body = c.body
                headers = c.headers.map { (it.getOrNull(0) ?: "") to (it.getOrNull(1) ?: "") }
                rules = c.rules
                defaultVerdict = c.defaultVerdict
                timeoutMs = c.timeoutMs.toString()
                authSapisid = c.authSapisid
                authOrigin = c.authOrigin
                // An imported check that relies on auth/timeouts shows them straight away.
                advancedOpen = c.authSapisid.isNotEmpty() || c.authOrigin.isNotEmpty() || c.headers.isNotEmpty()
            }
        }
    }

    fun draft() = ServiceCheckEntity(
        id = id, name = name, url = url, method = method, body = body,
        headers = headers.filter { it.first.isNotBlank() }.map { listOf(it.first, it.second) },
        rules = rules, defaultVerdict = defaultVerdict, timeoutMs = timeoutMs.toIntOrNull() ?: 8000,
        authSapisid = authSapisid, authOrigin = authOrigin,
    )

    val verdictChoices = Verdicts.map { Choice(it, verdictLabel(it)) }

    PhScreen(
        title = if (id == 0L) stringResource(R.string.check_new) else stringResource(R.string.check_edit),
        onBack = { nav.popBackStack() },
        actions = {
            if (id != 0L) TopBarAction(icon = PhIcons.Delete, contentDescription = stringResource(R.string.check_delete), onClick = { confirmDelete = true })
        },
        bottomBar = {
            PhButton(
                text = stringResource(R.string.check_test_on_server),
                kind = PhButtonKind.Outlined,
                icon = PhIcons.Play,
                enabled = url.isNotBlank(),
                onClick = { testServerPickerOpen = true },
            )
            Spacer(Modifier.weight(1f))
            PhButton(
                text = stringResource(R.string.check_save),
                enabled = name.isNotBlank() && url.isNotBlank(),
                onClick = { vm.save(draft()); nav.popBackStack() },
            )
        },
    ) {
        Column(modifier = Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp)) {
            Spacer(Modifier.height(8.dp))
            PhTextField(value = name, onValueChange = { name = it }, label = stringResource(R.string.check_field_name), placeholder = stringResource(R.string.check_field_name_placeholder))
            Spacer(Modifier.height(8.dp))
            PhTextField(
                value = url,
                onValueChange = { url = it },
                label = stringResource(R.string.check_field_url),
                placeholder = "https://…",
                supportingText = stringResource(R.string.check_field_url_hint),
                keyboardType = KeyboardType.Uri,
            )

            SectionHeader(text = stringResource(R.string.check_field_method))
            PhSegmented(
                choices = listOf(Choice("GET", methodLabel("GET")), Choice("POST", methodLabel("POST"))),
                selected = method,
                onSelect = { method = it },
            )
            if (method == "POST" || body.isNotEmpty()) {
                Spacer(Modifier.height(10.dp))
                PhTextField(
                    value = body,
                    onValueChange = { body = it },
                    label = stringResource(R.string.check_field_body),
                    singleLine = false,
                    minLines = 3,
                    textStyle = PhantomType.code,
                )
            }

            SectionHeader(text = stringResource(R.string.check_rules_kicker), description = stringResource(R.string.check_rules_hint))
            rules.forEachIndexed { index, rule ->
                RuleCard(
                    rule = rule,
                    index = index,
                    total = rules.size,
                    verdictChoices = verdictChoices,
                    onChange = { updated -> rules = rules.toMutableList().also { it[index] = updated } },
                    onRemove = { rules = rules.filterIndexed { i, _ -> i != index } },
                    onMoveUp = { rules = rules.toMutableList().also { it.add(index - 1, it.removeAt(index)) } },
                    onMoveDown = { rules = rules.toMutableList().also { it.add(index + 1, it.removeAt(index)) } },
                )
                Spacer(Modifier.height(10.dp))
            }
            PhButton(
                text = stringResource(R.string.check_rule_add),
                kind = PhButtonKind.Tonal,
                icon = PhIcons.Add,
                onClick = { rules = rules + CheckRuleSpec(match = "body_contains", value = "", verdict = "ok") },
            )

            SectionHeader(text = stringResource(R.string.check_default_verdict), description = stringResource(R.string.check_default_verdict_hint))
            PhChoiceChips(choices = verdictChoices, isSelected = { it == defaultVerdict }, onClick = { defaultVerdict = it }, colorOf = { badgeColor(verdictTone(it)) })

            SectionHeader(
                text = stringResource(R.string.check_advanced),
                description = stringResource(R.string.check_advanced_hint),
                action = {
                    IconButton(onClick = { advancedOpen = !advancedOpen }) {
                        Icon(if (advancedOpen) PhIcons.ArrowUp else PhIcons.ArrowDown, contentDescription = stringResource(R.string.check_advanced))
                    }
                },
            )
            AnimatedVisibility(visible = advancedOpen) {
                Column {
                    PairListEditor(title = stringResource(R.string.check_headers_kicker), pairs = headers, onChange = { headers = it })
                    Spacer(Modifier.height(8.dp))
                    PhTextField(
                        value = timeoutMs,
                        onValueChange = { v -> if (v.all { it.isDigit() }) timeoutMs = v },
                        label = stringResource(R.string.check_field_timeout),
                        keyboardType = KeyboardType.Number,
                    )
                    Spacer(Modifier.height(8.dp))
                    PhTextField(
                        value = authSapisid,
                        onValueChange = { authSapisid = it },
                        label = stringResource(R.string.check_field_sapisid),
                        supportingText = stringResource(R.string.check_field_sapisid_hint),
                        secret = true,
                    )
                    Spacer(Modifier.height(8.dp))
                    PhTextField(
                        value = authOrigin,
                        onValueChange = { authOrigin = it },
                        label = stringResource(R.string.check_field_origin),
                        placeholder = "https://aistudio.google.com",
                        keyboardType = KeyboardType.Uri,
                    )
                }
            }
            Spacer(Modifier.height(24.dp))
        }
    }

    if (testServerPickerOpen) {
        PhSheet(onDismiss = { testServerPickerOpen = false }, title = stringResource(R.string.check_test_pick_server), subtitle = stringResource(R.string.check_test_pick_hint)) {
            Column(modifier = Modifier.verticalScroll(rememberScrollState())) {
                servers.forEach { server ->
                    SheetOption(
                        text = server.name,
                        icon = PhIcons.Servers,
                        onClick = {
                            testServerPickerOpen = false
                            testSheetOpen = true
                            vm.testOnServer(draft(), server.id)
                        },
                    )
                }
            }
        }
    }

    if (testSheetOpen) {
        PhSheet(onDismiss = { testSheetOpen = false; vm.clearTest() }, title = stringResource(R.string.check_test_result)) {
            Column(modifier = Modifier.padding(horizontal = 24.dp).verticalScroll(rememberScrollState())) {
                val outcome = test.outcome
                when {
                    test.loading -> Row(verticalAlignment = Alignment.CenterVertically) {
                        CircularProgressIndicator(modifier = Modifier.padding(end = 16.dp))
                        Text(stringResource(R.string.check_test_running), style = MaterialTheme.typography.bodyLarge)
                    }
                    outcome != null -> {
                        val wire = outcome.verdict.wire
                        PhBadge(text = verdictLabel(wire), tone = verdictTone(wire))
                        Spacer(Modifier.height(10.dp))
                        Text(stringResource(R.string.check_test_status, outcome.status), style = MaterialTheme.typography.bodyMedium)
                        if (outcome.matchedRule.isNotEmpty()) {
                            Text(
                                stringResource(R.string.check_test_matched_rule, outcome.matchedRule),
                                style = MaterialTheme.typography.bodyMedium,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                                maxLines = 2,
                            )
                        }
                        outcome.error?.let {
                            Spacer(Modifier.height(8.dp))
                            InfoBanner(text = it, tone = BannerTone.ERROR, maxLines = 4)
                        }
                        test.bodyPreview?.takeIf { it.isNotBlank() }?.let { preview ->
                            Spacer(Modifier.height(10.dp))
                            Text(stringResource(R.string.check_test_body), style = MaterialTheme.typography.titleSmall)
                            PhCard { Text(text = preview, style = PhantomType.code) }
                        }
                    }
                    else -> InfoBanner(text = stringResource(R.string.check_test_failed), tone = BannerTone.ERROR)
                }
            }
        }
    }

    if (confirmDelete) {
        ConfirmDialog(
            title = stringResource(R.string.check_delete_title),
            text = stringResource(R.string.check_delete_text, name),
            confirmText = stringResource(R.string.common_delete),
            onConfirm = { vm.delete(id); nav.popBackStack() },
            onDismiss = { confirmDelete = false },
        )
    }
}

/** One "if … then verdict" rule. [index]/[total] drive the ↑/↓ reorder buttons — rules match
 * top-down, first hit wins (spec 8), so order is part of the logic here exactly as it is for
 * routing rules. */
@Composable
private fun RuleCard(
    rule: CheckRuleSpec,
    index: Int,
    total: Int,
    verdictChoices: List<Choice<String>>,
    onChange: (CheckRuleSpec) -> Unit,
    onRemove: () -> Unit,
    onMoveUp: () -> Unit,
    onMoveDown: () -> Unit,
) {
    PhCard {
        Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
            Text(
                text = stringResource(R.string.check_rule_number, index + 1),
                style = MaterialTheme.typography.titleSmall,
                modifier = Modifier.weight(1f),
            )
            IconButton(onClick = onMoveUp, enabled = index > 0) {
                Icon(PhIcons.ArrowUp, contentDescription = stringResource(R.string.common_move_up), tint = if (index > 0) PhantomColors.Gray else PhantomColors.Border)
            }
            IconButton(onClick = onMoveDown, enabled = index < total - 1) {
                Icon(PhIcons.ArrowDown, contentDescription = stringResource(R.string.common_move_down), tint = if (index < total - 1) PhantomColors.Gray else PhantomColors.Border)
            }
            IconButton(onClick = onRemove) {
                Icon(PhIcons.Delete, contentDescription = stringResource(R.string.check_rule_remove), tint = PhantomColors.Gray)
            }
        }
        Text(stringResource(R.string.check_rule_if), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        PhChoiceChips(
            choices = Matches.map { Choice(it, matchLabel(it)) },
            isSelected = { it == rule.match },
            onClick = { onChange(rule.copy(match = it)) },
        )
        if (rule.match == "header_contains") {
            PhTextField(value = rule.header, onValueChange = { onChange(rule.copy(header = it)) }, label = stringResource(R.string.check_rule_header))
            Spacer(Modifier.height(6.dp))
        }
        PhTextField(
            value = rule.value,
            onValueChange = { onChange(rule.copy(value = it)) },
            label = stringResource(R.string.check_rule_value),
            keyboardType = if (rule.match == "status_equals") KeyboardType.Number else KeyboardType.Text,
        )
        Spacer(Modifier.height(10.dp))
        Text(stringResource(R.string.check_rule_verdict), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        PhChoiceChips(
            choices = verdictChoices,
            isSelected = { it == rule.verdict },
            onClick = { onChange(rule.copy(verdict = it)) },
            colorOf = { badgeColor(verdictTone(it)) },
        )
    }
}
