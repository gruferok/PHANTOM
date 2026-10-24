package app.phantom.mobile.ui.route

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.height
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import app.phantom.data.entity.ServerEntity
import app.phantom.mobile.R
import app.phantom.mobile.ui.common.ellipsized
import app.phantom.mobile.ui.theme.Choice
import app.phantom.mobile.ui.theme.PhChoiceChips
import app.phantom.mobile.ui.theme.PhTextField
import app.phantom.mobile.ui.theme.PhantomColors
import app.phantom.mobile.ui.theme.SheetOption

private const val SERVER_PREFIX = "server:"
private const val SERVER_CHOICE = "server"

/** `outbound` values a [app.phantom.config.route.RuleSpec] accepts (spec 5.1): `proxy`, `direct`,
 * `block`, or a specific server. The three common ones are chips; "Конкретный сервер" reveals a
 * searchable radio list, since a subscription can hold hundreds of servers. */
@Composable
fun DestinationPicker(current: String, servers: List<ServerEntity>, onSelect: (String) -> Unit) {
    // Derived from the saved value, never a separate flag: the chip can't show "server" while the
    // rule would still be saved with its old destination.
    val serverMode = current.startsWith(SERVER_PREFIX)
    var query by remember { mutableStateOf("") }
    val chips = buildList {
        add(Choice("proxy", stringResource(R.string.route_dest_proxy)))
        add(Choice("direct", stringResource(R.string.route_dest_direct)))
        add(Choice("block", stringResource(R.string.route_dest_block)))
        if (servers.isNotEmpty()) add(Choice(SERVER_CHOICE, stringResource(R.string.route_dest_server)))
    }
    Column {
        PhChoiceChips(
            choices = chips,
            isSelected = { v -> if (v == SERVER_CHOICE) serverMode else !serverMode && current == v },
            onClick = { v ->
                if (v == SERVER_CHOICE) {
                    // Pick a real server right away (the first one); the list below lets the
                    // user change it.
                    if (!serverMode) servers.firstOrNull()?.let { onSelect("$SERVER_PREFIX${it.id}") }
                } else {
                    onSelect(v)
                }
            },
            colorOf = { v -> if (v == "block") PhantomColors.Red else null },
        )
        Text(
            text = destinationHint(if (serverMode) SERVER_CHOICE else current),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        if (serverMode) {
            Spacer(Modifier.height(8.dp))
            if (servers.size > 8) {
                PhTextField(value = query, onValueChange = { query = it }, label = stringResource(R.string.common_search))
                Spacer(Modifier.height(4.dp))
            }
            servers
                .filter { query.isBlank() || it.name.contains(query, ignoreCase = true) }
                .let { list -> list.take(MAX_SERVER_OPTIONS) + list.drop(MAX_SERVER_OPTIONS).filter { "$SERVER_PREFIX${it.id}" == current } }
                .forEach { server ->
                    val value = "$SERVER_PREFIX${server.id}"
                    SheetOption(text = server.name, selected = current == value, onClick = { onSelect(value) })
                }
        }
    }
}

private const val MAX_SERVER_OPTIONS = 50

@Composable
private fun destinationHint(value: String): String = when {
    value == "proxy" -> stringResource(R.string.route_dest_proxy_hint)
    value == "direct" -> stringResource(R.string.route_dest_direct_hint)
    value == "block" -> stringResource(R.string.route_dest_block_hint)
    else -> stringResource(R.string.route_dest_server_hint)
}

fun destinationLabel(outbound: String, servers: List<ServerEntity>): String = when {
    outbound == "proxy" -> "proxy"
    outbound == "direct" -> "direct"
    outbound == "block" -> "block"
    outbound.startsWith(SERVER_PREFIX) -> {
        val id = outbound.removePrefix(SERVER_PREFIX).toLongOrNull()
        servers.firstOrNull { it.id == id }?.name?.ellipsized(30) ?: outbound
    }
    else -> outbound
}

/** [destinationLabel] in the user's words: «Через прокси» rather than the wire value `proxy`. */
@Composable
fun destinationDisplay(outbound: String, servers: List<ServerEntity>): String = when (outbound) {
    "proxy" -> stringResource(R.string.route_dest_proxy)
    "direct" -> stringResource(R.string.route_dest_direct)
    "block" -> stringResource(R.string.route_dest_block)
    else -> destinationLabel(outbound, servers)
}

/** Colour of a rule's destination in the rules list: blocked is red, direct neutral, proxy accent. */
fun destinationColor(outbound: String): Color = when (outbound) {
    "block" -> PhantomColors.Red
    "direct" -> PhantomColors.Gray
    else -> PhantomColors.Pink
}
