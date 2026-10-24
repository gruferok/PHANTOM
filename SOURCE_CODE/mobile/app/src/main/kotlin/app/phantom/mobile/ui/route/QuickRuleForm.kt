package app.phantom.mobile.ui.route

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import app.phantom.config.RuleSetCatalog
import app.phantom.data.entity.ServerEntity
import app.phantom.mobile.R
import app.phantom.mobile.ui.common.SectionHeader
import app.phantom.mobile.ui.theme.Choice
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhChoiceChips
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhSheet
import app.phantom.mobile.ui.theme.PhTextField
import app.phantom.mobile.ui.theme.SheetOption

/** "Что ловим → куда" quick rule form (spec 10 p.5): a catalogue-backed rule-set search, or a
 * free-typed value for the other kinds, plus a destination — [RouteViewModel.addQuickRule]. Three
 * steps top to bottom, each with a one-line hint, and the add button disabled until there's a value. */
@Composable
fun QuickRuleForm(servers: List<ServerEntity>, onDismiss: () -> Unit, onAdd: (QuickRuleKind, String, String) -> Unit) {
    var kind by remember { mutableStateOf(QuickRuleKind.DOMAIN_SUFFIX) }
    var value by remember { mutableStateOf("") }
    var outbound by remember { mutableStateOf("proxy") }
    var ruleSetQuery by remember { mutableStateOf("") }

    PhSheet(onDismiss = onDismiss, title = stringResource(R.string.route_quick_title), subtitle = stringResource(R.string.route_quick_subtitle)) {
        Column(modifier = Modifier.verticalScroll(rememberScrollState())) {
            Column(modifier = Modifier.padding(horizontal = 24.dp)) {
                SectionHeader(text = stringResource(R.string.route_quick_step_kind))
                PhChoiceChips(
                    choices = listOf(
                        Choice(QuickRuleKind.DOMAIN_SUFFIX, stringResource(R.string.route_kind_domain_suffix)),
                        Choice(QuickRuleKind.DOMAIN, stringResource(R.string.route_kind_domain)),
                        Choice(QuickRuleKind.RULE_SET, stringResource(R.string.route_kind_rule_set)),
                        Choice(QuickRuleKind.PACKAGE, stringResource(R.string.route_kind_package)),
                        Choice(QuickRuleKind.IP_CIDR, stringResource(R.string.route_kind_ip_cidr)),
                        Choice(QuickRuleKind.PORT, stringResource(R.string.route_kind_port)),
                    ),
                    isSelected = { it == kind },
                    onClick = { kind = it; value = "" },
                )

                SectionHeader(text = stringResource(R.string.route_quick_step_value), description = stringResource(quickValueHint(kind)))
                if (kind == QuickRuleKind.RULE_SET) {
                    PhTextField(
                        value = ruleSetQuery,
                        onValueChange = { ruleSetQuery = it },
                        label = stringResource(R.string.route_quick_ruleset_search),
                        placeholder = "youtube",
                        trailingIcon = { Icon(PhIcons.Search, contentDescription = null) },
                    )
                }
            }
            if (kind == QuickRuleKind.RULE_SET) {
                RuleSetCatalog.names
                    .filter { ruleSetQuery.isBlank() || it.contains(ruleSetQuery, ignoreCase = true) }
                    .take(30)
                    .forEach { name -> SheetOption(text = name, selected = value == name, onClick = { value = name }) }
            } else {
                PhTextField(
                    value = value,
                    onValueChange = { value = it },
                    label = stringResource(quickValueLabel(kind)),
                    placeholder = quickValuePlaceholder(kind),
                    keyboardType = if (kind == QuickRuleKind.PORT) KeyboardType.Number else KeyboardType.Uri,
                    modifier = Modifier.padding(horizontal = 24.dp),
                )
            }

            Column(modifier = Modifier.padding(horizontal = 24.dp)) {
                SectionHeader(text = stringResource(R.string.route_quick_step_where))
                DestinationPicker(current = outbound, servers = servers, onSelect = { outbound = it })

                Spacer(Modifier.height(20.dp))
                PhButton(
                    text = stringResource(R.string.route_quick_add),
                    icon = PhIcons.Add,
                    enabled = value.isNotBlank(),
                    modifier = Modifier.fillMaxWidth(),
                    onClick = {
                        onAdd(kind, value, outbound)
                        onDismiss()
                    },
                )
            }
        }
    }
}

private fun quickValueLabel(kind: QuickRuleKind): Int = when (kind) {
    QuickRuleKind.DOMAIN -> R.string.route_kind_domain
    QuickRuleKind.DOMAIN_SUFFIX -> R.string.route_kind_domain_suffix
    QuickRuleKind.IP_CIDR -> R.string.route_kind_ip_cidr
    QuickRuleKind.RULE_SET -> R.string.route_kind_rule_set
    QuickRuleKind.PACKAGE -> R.string.route_kind_package
    QuickRuleKind.PORT -> R.string.route_kind_port
}

private fun quickValueHint(kind: QuickRuleKind): Int = when (kind) {
    QuickRuleKind.DOMAIN -> R.string.route_kind_domain_hint
    QuickRuleKind.DOMAIN_SUFFIX -> R.string.route_kind_domain_suffix_hint
    QuickRuleKind.IP_CIDR -> R.string.route_kind_ip_cidr_hint
    QuickRuleKind.RULE_SET -> R.string.route_kind_rule_set_hint
    QuickRuleKind.PACKAGE -> R.string.route_kind_package_hint
    QuickRuleKind.PORT -> R.string.route_kind_port_hint
}

private fun quickValuePlaceholder(kind: QuickRuleKind): String = when (kind) {
    QuickRuleKind.DOMAIN -> "www.example.com"
    QuickRuleKind.DOMAIN_SUFFIX -> "example.com"
    QuickRuleKind.IP_CIDR -> "192.168.0.0/16"
    QuickRuleKind.RULE_SET -> ""
    QuickRuleKind.PACKAGE -> "org.telegram.messenger"
    QuickRuleKind.PORT -> "443"
}
