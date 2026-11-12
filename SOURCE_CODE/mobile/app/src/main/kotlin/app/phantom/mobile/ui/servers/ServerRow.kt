package app.phantom.mobile.ui.servers

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import app.phantom.checks.ServerMarker
import app.phantom.config.model.CoreKind
import app.phantom.coreapi.Verdict
import app.phantom.data.entity.ServerCheckStatsEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.mobile.R
import app.phantom.mobile.ui.common.formatMbit
import app.phantom.mobile.ui.common.latencyColor
import app.phantom.mobile.ui.common.latencyText
import app.phantom.mobile.ui.common.verdictLabel
import app.phantom.mobile.ui.common.verdictTone
import app.phantom.mobile.ui.theme.BadgeTone
import app.phantom.mobile.ui.theme.PhBadge
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhantomColors

/** One row of the servers list (spec 10 p.2): name in one line however long it is, protocol, exit
 * country, colour-coded ping, check verdicts, measured speed. Tapping the row selects the server;
 * the "⋮" button ([onMore]) opens the rest of the actions. [selected] marks the active server with a
 * pink outline and a check. Pure/stateless — the caller resolves verdicts and click behaviour, which
 * keeps this cheap to render for a whole subscription and easy to test in isolation
 * ([app.phantom.mobile.ui.servers.ServerRowTest], the 4000-character name case). */
@Composable
fun ServerRow(
    server: ServerEntity,
    verdicts: List<Verdict>,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    selected: Boolean = false,
    onMore: (() -> Unit)? = null,
    /** Per-stage verdicts; the row shows which tests this address passes, not just a verdict
     * count. Empty when nothing has been measured — which is not the same as failing. */
    markers: List<ServerMarker> = emptyList(),
    /** Optional check-stats: used to show the failure counter and blacklist status. */
    stats: ServerCheckStatsEntity? = null,
) {
    PhCard(onClick = onClick, selected = selected, modifier = modifier, contentPadding = PaddingValues(start = 16.dp, top = 12.dp, bottom = 12.dp, end = 4.dp)) {
        Row(modifier = Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Column(modifier = Modifier.weight(1f)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    if (selected) {
                        Icon(PhIcons.CheckCircle, contentDescription = stringResource(R.string.servers_selected), tint = PhantomColors.Pink, modifier = Modifier.size(18.dp))
                        Spacer(Modifier.size(6.dp))
                    }
                    Text(
                        text = server.name,
                        style = MaterialTheme.typography.bodyLarge.copy(fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                Spacer(Modifier.height(2.dp))
                Text(
                    text = listOfNotNull(displayType(server), server.exitCountry, server.dlBps.takeIf { it > 0 }?.let { "↓ ${formatMbit(it)}" })
                        .joinToString(" · "),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                if (verdicts.isNotEmpty()) {
                    Spacer(Modifier.height(6.dp))
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        verdicts.take(MAX_BADGES).forEach { v -> PhBadge(text = verdictLabel(v.wire), tone = verdictTone(v.wire)) }
                    }
                }
                val passed = markers.count { it.passed }
                val failed = markers.count { !it.passed }
                if (passed > 0 || failed > 0) {
                    Spacer(Modifier.height(6.dp))
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        if (passed > 0) {
                            PhBadge(
                                text = stringResource(R.string.servers_markers_passed, passed, markers.size),
                                tone = BadgeTone.ACCENT,
                            )
                        }
                        if (failed > 0) {
                            PhBadge(
                                text = stringResource(R.string.servers_markers_failed, failed),
                                tone = BadgeTone.BLOCKED,
                            )
                        }
                    }
                }
                // Blacklist / fail counter indicator.
                val failCount = stats?.failCount ?: 0
                if (stats?.isBlacklisted == true || failCount > 0) {
                    Spacer(Modifier.height(6.dp))
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        if (stats?.isBlacklisted == true) {
                            PhBadge(
                                text = stringResource(R.string.servers_blacklisted, stats.failCount),
                                tone = BadgeTone.BLOCKED,
                            )
                        } else if (failCount > 0) {
                            PhBadge(
                                text = stringResource(R.string.servers_fail_count, failCount),
                                tone = BadgeTone.ACCENT,
                            )
                        }
                    }
                }
            }
            Spacer(Modifier.size(8.dp))
            Text(
                text = latencyText(server.latencyMs),
                style = MaterialTheme.typography.labelLarge,
                color = latencyColor(server.latencyMs),
                maxLines = 1,
            )
            if (onMore != null) {
                IconButton(onClick = onMore) {
                    Icon(PhIcons.MoreVert, contentDescription = stringResource(R.string.servers_more_actions), tint = PhantomColors.Gray)
                }
            } else {
                Spacer(Modifier.size(12.dp))
            }
        }
    }
}

private const val MAX_BADGES = 3

private fun displayType(server: ServerEntity): String =
    if (server.spec.core == CoreKind.XRAY) "${server.spec.protocol} · xray" else server.spec.protocol
