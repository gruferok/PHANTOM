package app.phantom.mobile.ui.subs

import android.text.format.DateUtils
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.ExtendedFloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.ui.common.LocalShowMessage
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.formatBytes
import app.phantom.mobile.ui.common.formatDate
import app.phantom.mobile.ui.common.urlHost
import app.phantom.mobile.ui.theme.BadgeTone
import app.phantom.mobile.ui.theme.BannerTone
import app.phantom.mobile.ui.theme.EmptyState
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhBadge
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhantomColors

@Composable
fun SubscriptionsScreen(
    nav: NavHostController,
    deps: AppDependencies,
    vm: SubscriptionsViewModel = viewModel(factory = SubscriptionsViewModel.factory(deps)),
) {
    val list by vm.list.collectAsStateWithLifecycle()
    val showMessage = LocalShowMessage.current
    val msgRefreshing = stringResource(R.string.subs_msg_refreshing)

    PhScreen(
        title = stringResource(R.string.subs_title),
        onBack = { nav.popBackStack() },
        floatingActionButton = {
            if (list.isNotEmpty()) {
                ExtendedFloatingActionButton(
                    onClick = { nav.navigate(Routes.subEdit(0L)) },
                    icon = { Icon(PhIcons.Add, contentDescription = null) },
                    text = { Text(stringResource(R.string.subs_add)) },
                )
            }
        },
    ) {
        if (list.isEmpty()) {
            EmptyState(
                icon = PhIcons.Subscriptions,
                title = stringResource(R.string.subs_empty_title),
                message = stringResource(R.string.subs_empty_text),
                actionText = stringResource(R.string.subs_add),
                onAction = { nav.navigate(Routes.subEdit(0L)) },
                secondaryText = stringResource(R.string.subs_empty_import),
                onSecondary = { nav.navigate(Routes.IMPORT) },
            )
        } else {
            LazyColumn(
                modifier = Modifier.weight(1f).fillMaxWidth(),
                contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 4.dp, bottom = 96.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                items(list, key = { it.id }) { sub ->
                    SubscriptionRow(
                        sub = sub,
                        onClick = { nav.navigate(Routes.subEdit(sub.id)) },
                        onRefresh = { vm.refresh(sub.id); showMessage(msgRefreshing) },
                    )
                }
            }
        }
    }
}

@Composable
private fun SubscriptionRow(sub: SubscriptionEntity, onClick: () -> Unit, onRefresh: () -> Unit) {
    PhCard(onClick = onClick, contentPadding = PaddingValues(start = 16.dp, top = 14.dp, bottom = 14.dp, end = 4.dp)) {
        Row(modifier = Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Column(modifier = Modifier.weight(1f)) {
                Text(text = sub.name, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(
                    text = urlHost(sub.url),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            IconButton(onClick = onRefresh) {
                Icon(PhIcons.Refresh, contentDescription = stringResource(R.string.subs_refresh), tint = PhantomColors.Pink)
            }
        }

        Column(modifier = Modifier.fillMaxWidth().padding(end = 12.dp)) {
            if (sub.total > 0) {
                Spacer(Modifier.height(10.dp))
                val used = sub.download + sub.upload
                LinearProgressIndicator(
                    progress = { (used.toFloat() / sub.total).coerceIn(0f, 1f) },
                    modifier = Modifier.fillMaxWidth(),
                    color = if (used >= sub.total) PhantomColors.Red else PhantomColors.Pink,
                    trackColor = PhantomColors.Layer,
                    drawStopIndicator = {},
                )
                Spacer(Modifier.height(6.dp))
                Text(
                    text = stringResource(R.string.subs_traffic, formatBytes(used), formatBytes(sub.total)),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }

            Spacer(Modifier.height(10.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                if (sub.autoUpdateHours > 0) {
                    PhBadge(text = stringResource(R.string.subs_auto_every_hours, sub.autoUpdateHours), tone = BadgeTone.NEUTRAL)
                } else {
                    PhBadge(text = stringResource(R.string.subs_auto_off), tone = BadgeTone.NEUTRAL)
                }
                if (sub.expire > 0) {
                    val expired = sub.expire * 1000 < System.currentTimeMillis()
                    PhBadge(
                        text = if (expired) stringResource(R.string.subs_expired) else stringResource(R.string.subs_expire, formatDate(sub.expire)),
                        tone = if (expired) BadgeTone.BLOCKED else BadgeTone.NEUTRAL,
                    )
                }
                if (sub.unparsedCount > 0) PhBadge(text = stringResource(R.string.subs_unparsed_count, sub.unparsedCount), tone = BadgeTone.UNKNOWN)
            }
            if (sub.lastUpdateAt > 0) {
                Spacer(Modifier.height(6.dp))
                Text(
                    text = stringResource(
                        R.string.subs_updated_at,
                        DateUtils.getRelativeTimeSpanString(sub.lastUpdateAt, System.currentTimeMillis(), DateUtils.MINUTE_IN_MILLIS).toString(),
                    ),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            sub.lastUpdateError?.let {
                Spacer(Modifier.height(10.dp))
                InfoBanner(text = it, tone = BannerTone.ERROR, maxLines = 3)
            }
        }
    }
}
