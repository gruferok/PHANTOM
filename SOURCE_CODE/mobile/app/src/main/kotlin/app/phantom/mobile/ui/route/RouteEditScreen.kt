package app.phantom.mobile.ui.route

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.config.route.AppsMode
import app.phantom.config.route.RuleSpec
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.ui.common.LocalShowMessage
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.SectionHeader
import app.phantom.mobile.ui.theme.BadgeTone
import app.phantom.mobile.ui.theme.BannerTone
import app.phantom.mobile.ui.theme.ChevronIcon
import app.phantom.mobile.ui.theme.Choice
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhBadge
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhListGroup
import app.phantom.mobile.ui.theme.PhListItem
import app.phantom.mobile.ui.theme.PhSegmented
import app.phantom.mobile.ui.theme.PhTextField
import app.phantom.mobile.ui.theme.PhantomColors

@Composable
fun RouteEditScreen(nav: NavHostController, deps: AppDependencies, id: Long) {
    // Shared with AppPickerScreen (same route/{id} back-stack entry): apps picked there must
    // show up here without a DB round trip, and a save here must not clobber what was picked.
    val entry = remember(id) { nav.getBackStackEntry(Routes.routeEdit(id)) }
    val vm: RouteViewModel = viewModel(viewModelStoreOwner = entry, factory = RouteViewModel.factory(deps, id))

    val state by vm.edit.collectAsStateWithLifecycle()
    val servers by vm.servers.collectAsStateWithLifecycle()
    var quickFormOpen by remember { mutableStateOf(false) }
    var editingIndex by remember { mutableIntStateOf(-1) }
    val showMessage = LocalShowMessage.current
    val msgSaved = stringResource(R.string.route_msg_saved)

    PhScreen(
        title = if (id == 0L) stringResource(R.string.route_new) else stringResource(R.string.route_edit),
        onBack = { nav.popBackStack() },
        bottomBar = {
            PhButton(
                text = stringResource(R.string.route_save),
                enabled = state.name.isNotBlank(),
                modifier = Modifier.fillMaxWidth(),
                onClick = { vm.save(); showMessage(msgSaved) },
            )
        },
    ) {
        LazyColumn(
            modifier = Modifier.weight(1f).fillMaxWidth(),
            contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 8.dp, bottom = 24.dp),
        ) {
            item {
                PhTextField(
                    value = state.name,
                    onValueChange = { vm.setName(it) },
                    label = stringResource(R.string.route_field_name),
                    placeholder = stringResource(R.string.route_field_name_placeholder),
                )

                SectionHeader(text = stringResource(R.string.route_final_label), description = stringResource(R.string.route_final_hint))
                PhSegmented(
                    choices = listOf(
                        Choice("proxy", stringResource(R.string.route_dest_proxy)),
                        Choice("direct", stringResource(R.string.route_dest_direct)),
                    ),
                    selected = state.final,
                    onSelect = { vm.setFinal(it) },
                )

                SectionHeader(text = stringResource(R.string.route_apps_kicker), description = stringResource(R.string.route_apps_hint))
                PhListGroup {
                    PhListItem(
                        title = appsSummary(state.appsMode, state.apps.size),
                        icon = PhIcons.Apps,
                        onClick = { nav.navigate(Routes.routeApps(id)) },
                        trailing = { ChevronIcon() },
                    )
                }

                if (state.skipped.isNotEmpty()) {
                    Spacer(Modifier.height(12.dp))
                    InfoBanner(
                        text = stringResource(R.string.route_skipped_kicker) + ":\n" + state.skipped.joinToString("\n"),
                        tone = BannerTone.WARNING,
                        maxLines = 8,
                    )
                }

                SectionHeader(
                    text = stringResource(R.string.route_rules_kicker),
                    description = stringResource(R.string.route_rules_hint),
                    action = {
                        PhButton(text = stringResource(R.string.route_quick_add), kind = PhButtonKind.Tonal, icon = PhIcons.Add, onClick = { quickFormOpen = true })
                    },
                )
                if (state.rules.isEmpty()) {
                    InfoBanner(text = stringResource(R.string.route_rules_empty))
                }
            }
            itemsIndexed(state.rules) { index, rule ->
                RuleRow(
                    index = index,
                    total = state.rules.size,
                    title = rule.name.ifBlank { ruleSummary(rule) },
                    subtitle = if (rule.name.isBlank()) null else ruleSummary(rule),
                    destination = destinationDisplay(rule.outbound, servers),
                    destinationColor = destinationColor(rule.outbound),
                    ruleSetNames = rule.ruleSet,
                    ruleSetStatus = { name -> vm.ruleSetStatus(name) },
                    onMoveUp = { vm.moveRule(index, index - 1) },
                    onMoveDown = { vm.moveRule(index, index + 1) },
                    onClick = { editingIndex = index },
                )
                Spacer(Modifier.height(8.dp))
            }
        }
    }

    if (quickFormOpen) {
        QuickRuleForm(servers = servers, onDismiss = { quickFormOpen = false }, onAdd = { kind, value, outbound -> vm.addQuickRule(kind, value, outbound) })
    }

    if (editingIndex in state.rules.indices) {
        RuleEditSheet(
            rule = state.rules[editingIndex],
            servers = servers,
            onDismiss = { editingIndex = -1 },
            onSave = { updated -> vm.updateRule(editingIndex, updated) },
            onRemove = { vm.removeRule(editingIndex) },
        )
    }
}

@Composable
private fun RuleRow(
    index: Int,
    total: Int,
    title: String,
    subtitle: String?,
    destination: String,
    destinationColor: Color,
    ruleSetNames: List<String>,
    ruleSetStatus: suspend (String) -> RuleSetStatus,
    onMoveUp: () -> Unit,
    onMoveDown: () -> Unit,
    onClick: () -> Unit,
) {
    PhCard(onClick = onClick, contentPadding = PaddingValues(start = 16.dp, top = 10.dp, bottom = 10.dp, end = 4.dp)) {
        Row(modifier = Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Column(modifier = Modifier.weight(1f)) {
                Text(text = title, style = MaterialTheme.typography.bodyLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
                if (subtitle != null) {
                    Text(
                        text = subtitle,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                Spacer(Modifier.height(4.dp))
                Text(
                    text = "→ $destination",
                    style = MaterialTheme.typography.labelLarge,
                    color = destinationColor,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                if (ruleSetNames.isNotEmpty()) {
                    Spacer(Modifier.height(6.dp))
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        ruleSetNames.take(3).forEach { rs -> RuleSetBadge(name = rs, statusOf = ruleSetStatus) }
                    }
                }
            }
            Column {
                IconButton(onClick = onMoveUp, enabled = index > 0) {
                    Icon(PhIcons.ArrowUp, contentDescription = stringResource(R.string.common_move_up), tint = if (index > 0) PhantomColors.Gray else PhantomColors.Border)
                }
                IconButton(onClick = onMoveDown, enabled = index < total - 1) {
                    Icon(PhIcons.ArrowDown, contentDescription = stringResource(R.string.common_move_down), tint = if (index < total - 1) PhantomColors.Gray else PhantomColors.Border)
                }
            }
        }
    }
}

@Composable
private fun RuleSetBadge(name: String, statusOf: suspend (String) -> RuleSetStatus) {
    val status by produceState<RuleSetStatus?>(initialValue = null, name) { value = statusOf(name) }
    val tone = when (status) {
        RuleSetStatus.DOWNLOADED -> BadgeTone.OK
        RuleSetStatus.ERROR -> BadgeTone.BLOCKED
        RuleSetStatus.NOT_DOWNLOADED, null -> BadgeTone.NEUTRAL
    }
    PhBadge(text = name, tone = tone)
}

/** What the rule matches, in one line: the first few domains/IPs/apps/ports it lists. */
@Composable
private fun ruleSummary(rule: RuleSpec): String {
    val parts = rule.domain + rule.domainSuffix.map { "*.$it" } + rule.ipCidr + rule.ruleSet + rule.packageName + rule.port.map { ":$it" }
    return if (parts.isEmpty()) stringResource(R.string.route_rule_unnamed) else parts.take(4).joinToString(", ") + if (parts.size > 4) " …" else ""
}

@Composable
private fun appsSummary(mode: AppsMode, count: Int): String = when (mode) {
    AppsMode.ALL -> stringResource(R.string.route_apps_summary_all)
    AppsMode.ONLY -> stringResource(R.string.route_apps_summary_only, count)
    AppsMode.EXCEPT -> stringResource(R.string.route_apps_summary_except, count)
}
