package app.phantom.mobile.ui.route

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import app.phantom.config.route.RuleSpec
import app.phantom.data.entity.ServerEntity
import app.phantom.mobile.R
import app.phantom.mobile.ui.common.SectionHeader
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhSheet
import app.phantom.mobile.ui.theme.PhTextField

/** Editor for one existing rule in a profile (spec 10 p.5). Covers the matchers the quick form
 * can produce — domain/suffix/IP-CIDR/rule-set/package/port — plus name and destination; fields
 * this app has no dedicated editor for (network/protocol/wifi/sniffers/strategy/...) pass through
 * unchanged, since imported rules can carry them even though this sheet doesn't expose them. */
@Composable
fun RuleEditSheet(rule: RuleSpec, servers: List<ServerEntity>, onDismiss: () -> Unit, onSave: (RuleSpec) -> Unit, onRemove: () -> Unit) {
    var name by remember(rule) { mutableStateOf(rule.name) }
    var domain by remember(rule) { mutableStateOf(rule.domain.joinToString(", ")) }
    var domainSuffix by remember(rule) { mutableStateOf(rule.domainSuffix.joinToString(", ")) }
    var ipCidr by remember(rule) { mutableStateOf(rule.ipCidr.joinToString(", ")) }
    var ruleSet by remember(rule) { mutableStateOf(rule.ruleSet.joinToString(", ")) }
    var packageName by remember(rule) { mutableStateOf(rule.packageName.joinToString(", ")) }
    var port by remember(rule) { mutableStateOf(rule.port.joinToString(", ")) }
    var outbound by remember(rule) { mutableStateOf(rule.outbound) }
    val listHint = stringResource(R.string.route_list_hint)

    PhSheet(onDismiss = onDismiss, title = stringResource(R.string.route_rule_edit_title)) {
        Column(modifier = Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 24.dp)) {
            PhTextField(value = name, onValueChange = { name = it }, label = stringResource(R.string.route_rule_name), supportingText = stringResource(R.string.route_rule_name_hint))

            SectionHeader(text = stringResource(R.string.route_quick_kind_label), description = listHint)
            PhTextField(value = domain, onValueChange = { domain = it }, label = stringResource(R.string.route_kind_domain), placeholder = "example.com", keyboardType = KeyboardType.Uri)
            Spacer(Modifier.height(8.dp))
            PhTextField(value = domainSuffix, onValueChange = { domainSuffix = it }, label = stringResource(R.string.route_kind_domain_suffix), placeholder = "google.com", keyboardType = KeyboardType.Uri)
            Spacer(Modifier.height(8.dp))
            PhTextField(value = ipCidr, onValueChange = { ipCidr = it }, label = stringResource(R.string.route_kind_ip_cidr), placeholder = "10.0.0.0/8", keyboardType = KeyboardType.Uri)
            Spacer(Modifier.height(8.dp))
            PhTextField(value = ruleSet, onValueChange = { ruleSet = it }, label = stringResource(R.string.route_kind_rule_set), placeholder = "geosite-youtube")
            Spacer(Modifier.height(8.dp))
            PhTextField(value = packageName, onValueChange = { packageName = it }, label = stringResource(R.string.route_kind_package), placeholder = "org.telegram.messenger")
            Spacer(Modifier.height(8.dp))
            PhTextField(value = port, onValueChange = { port = it }, label = stringResource(R.string.route_kind_port), placeholder = "443", keyboardType = KeyboardType.Number)

            SectionHeader(text = stringResource(R.string.route_destination_label))
            DestinationPicker(current = outbound, servers = servers, onSelect = { outbound = it })

            Spacer(Modifier.height(20.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                PhButton(
                    text = stringResource(R.string.route_rule_remove),
                    kind = PhButtonKind.Danger,
                    icon = PhIcons.Delete,
                    onClick = { onRemove(); onDismiss() },
                )
                Spacer(Modifier.weight(1f))
                PhButton(
                    text = stringResource(R.string.route_rule_save),
                    onClick = {
                        onSave(
                            rule.copy(
                                name = name,
                                domain = splitList(domain),
                                domainSuffix = splitList(domainSuffix),
                                ipCidr = splitList(ipCidr),
                                ruleSet = splitList(ruleSet),
                                packageName = splitList(packageName),
                                port = splitList(port).mapNotNull { it.toIntOrNull() },
                                outbound = outbound,
                            ),
                        )
                        onDismiss()
                    },
                )
            }
            Spacer(Modifier.height(8.dp).fillMaxWidth())
        }
    }
}

private fun splitList(text: String): List<String> = text.split(",").map { it.trim() }.filter { it.isNotEmpty() }
