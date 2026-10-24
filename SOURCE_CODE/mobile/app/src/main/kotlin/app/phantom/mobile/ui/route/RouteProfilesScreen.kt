package app.phantom.mobile.ui.route

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExtendedFloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.data.entity.RouteProfileEntity
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.ui.common.LocalShowMessage
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.theme.BadgeTone
import app.phantom.mobile.ui.theme.ConfirmDialog
import app.phantom.mobile.ui.theme.EmptyState
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhBadge
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhantomColors

/**
 * Профили маршрутизации (spec 10 p.5) — вкладка нижней панели. Активный профиль отмечен меткой и
 * розовой рамкой; сделать активным другой — одна кнопка в его карточке, удалить — через меню «⋮»
 * с подтверждением.
 */
@Composable
fun RouteProfilesScreen(
    nav: NavHostController,
    deps: AppDependencies,
    vm: RouteViewModel = viewModel(factory = RouteViewModel.factory(deps)),
) {
    val profiles by vm.profiles.collectAsStateWithLifecycle()
    val activeId by vm.activeRouteId.collectAsStateWithLifecycle()
    var deleting by remember { mutableStateOf<RouteProfileEntity?>(null) }
    val showMessage = LocalShowMessage.current
    val msgActivated = stringResource(R.string.route_msg_activated)

    PhScreen(
        title = stringResource(R.string.route_title),
        floatingActionButton = {
            if (profiles.isNotEmpty()) {
                ExtendedFloatingActionButton(
                    onClick = { nav.navigate(Routes.routeEdit(0L)) },
                    icon = { Icon(PhIcons.Add, contentDescription = null) },
                    text = { Text(stringResource(R.string.route_add)) },
                )
            }
        },
    ) {
        if (profiles.isEmpty()) {
            EmptyState(
                icon = PhIcons.Route,
                title = stringResource(R.string.route_empty_title),
                message = stringResource(R.string.route_about),
                actionText = stringResource(R.string.route_add),
                onAction = { nav.navigate(Routes.routeEdit(0L)) },
                secondaryText = stringResource(R.string.route_empty_import),
                onSecondary = { nav.navigate(Routes.IMPORT) },
            )
        } else {
            LazyColumn(
                modifier = Modifier.weight(1f).fillMaxWidth(),
                contentPadding = PaddingValues(start = 16.dp, end = 16.dp, top = 4.dp, bottom = 96.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                item { InfoBanner(text = stringResource(R.string.route_about)) }
                items(profiles, key = { it.id }) { profile ->
                    ProfileCard(
                        profile = profile,
                        active = profile.id == activeId,
                        onOpen = { nav.navigate(Routes.routeEdit(profile.id)) },
                        onActivate = { vm.activate(profile.id); showMessage(msgActivated) },
                        onDelete = { deleting = profile },
                    )
                }
            }
        }
    }

    deleting?.let { profile ->
        ConfirmDialog(
            title = stringResource(R.string.route_delete_title),
            text = stringResource(R.string.route_delete_text, profile.name),
            confirmText = stringResource(R.string.common_delete),
            onConfirm = { vm.delete(profile.id) },
            onDismiss = { deleting = null },
        )
    }
}

@Composable
private fun ProfileCard(profile: RouteProfileEntity, active: Boolean, onOpen: () -> Unit, onActivate: () -> Unit, onDelete: () -> Unit) {
    var menuOpen by remember { mutableStateOf(false) }
    PhCard(onClick = onOpen, selected = active, contentPadding = PaddingValues(start = 16.dp, top = 12.dp, bottom = 12.dp, end = 4.dp)) {
        Row(modifier = Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Column(modifier = Modifier.weight(1f)) {
                Text(text = profile.name, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(
                    text = pluralStringResource(R.plurals.route_rules_count, profile.route.rules.size, profile.route.rules.size) +
                        " · " + finalLabel(profile.route.final),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            if (active) PhBadge(text = stringResource(R.string.route_active), tone = BadgeTone.OK)
            Box {
                IconButton(onClick = { menuOpen = true }) {
                    Icon(PhIcons.MoreVert, contentDescription = stringResource(R.string.common_more), tint = PhantomColors.Gray)
                }
                DropdownMenu(expanded = menuOpen, onDismissRequest = { menuOpen = false }, containerColor = PhantomColors.Surface) {
                    DropdownMenuItem(
                        text = { Text(stringResource(R.string.route_edit_action)) },
                        leadingIcon = { Icon(PhIcons.Edit, contentDescription = null) },
                        onClick = { menuOpen = false; onOpen() },
                    )
                    DropdownMenuItem(
                        text = { Text(stringResource(R.string.common_delete), color = PhantomColors.Red) },
                        leadingIcon = { Icon(PhIcons.Delete, contentDescription = null, tint = PhantomColors.Red) },
                        onClick = { menuOpen = false; onDelete() },
                    )
                }
            }
        }
        if (!active) {
            PhButton(text = stringResource(R.string.route_activate), kind = PhButtonKind.Tonal, icon = PhIcons.Check, onClick = onActivate)
        }
    }
}

@Composable
private fun finalLabel(final: String): String = when (final) {
    "direct" -> stringResource(R.string.route_final_summary_direct)
    else -> stringResource(R.string.route_final_summary_proxy)
}
