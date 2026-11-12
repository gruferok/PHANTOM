package app.phantom.mobile.ui.route

import android.content.pm.ApplicationInfo
import android.content.pm.PackageManager
import android.os.Build
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.config.route.AppsMode
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.theme.CheckRow
import app.phantom.mobile.ui.theme.Choice
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhSegmented
import app.phantom.mobile.ui.theme.PhTextField
import app.phantom.mobile.ui.theme.SwitchRow
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

private data class AppInfo(val label: String, val packageName: String, val isSystem: Boolean)

/** App picker for a routing profile's tun include/exclude list (spec 10 p.5): search, system
 * apps hidden by default, `QUERY_ALL_PACKAGES` (already declared in `:service`'s manifest). Both
 * "Готово" and the back gesture keep the choice — leaving this screen never silently drops it. */
@Composable
fun AppPickerScreen(nav: NavHostController, deps: AppDependencies, id: Long) {
    val entry = remember(id) { nav.getBackStackEntry(Routes.routeEdit(id)) }
    val vm: RouteViewModel = viewModel(viewModelStoreOwner = entry, factory = RouteViewModel.factory(deps, id))
    val state by vm.edit.collectAsStateWithLifecycle()

    val context = LocalContext.current
    var mode by remember(state.appsMode) { mutableStateOf(state.appsMode) }
    var selected by remember(state.apps) { mutableStateOf(state.apps.toSet()) }
    var showSystem by remember { mutableStateOf(false) }
    var query by remember { mutableStateOf("") }

    val allApps by produceState<List<AppInfo>?>(initialValue = null) {
        value = withContext(Dispatchers.IO) { loadInstalledApps(context.packageManager) }
    }
    val filtered = allApps.orEmpty()
        .filter { showSystem || !it.isSystem || it.packageName in selected }
        .filter { query.isBlank() || it.label.contains(query, ignoreCase = true) || it.packageName.contains(query, ignoreCase = true) }

    fun commitAndBack() {
        vm.setApps(mode, selected.toList())
        nav.popBackStack()
    }
    BackHandler { commitAndBack() }

    PhScreen(
        title = stringResource(R.string.route_apps_title),
        onBack = { commitAndBack() },
        actions = { TextButton(onClick = { commitAndBack() }) { Text(stringResource(R.string.route_apps_done)) } },
    ) {
        Column(modifier = Modifier.fillMaxWidth().padding(horizontal = 16.dp)) {
            PhSegmented(
                choices = listOf(
                    Choice(AppsMode.ALL, stringResource(R.string.route_apps_all)),
                    Choice(AppsMode.ONLY, stringResource(R.string.route_apps_only)),
                    Choice(AppsMode.EXCEPT, stringResource(R.string.route_apps_except)),
                ),
                selected = mode,
                onSelect = { mode = it },
            )
            Spacer(Modifier.height(10.dp))
            InfoBanner(
                text = when (mode) {
                    AppsMode.ALL -> stringResource(R.string.route_apps_mode_all_hint)
                    AppsMode.ONLY -> stringResource(R.string.route_apps_mode_only_hint, selected.size)
                    AppsMode.EXCEPT -> stringResource(R.string.route_apps_mode_except_hint, selected.size)
                },
            )
        }

        if (mode != AppsMode.ALL) {
            Column(modifier = Modifier.fillMaxWidth().padding(start = 16.dp, end = 16.dp, top = 10.dp)) {
                PhTextField(
                    value = query,
                    onValueChange = { query = it },
                    label = stringResource(R.string.route_apps_search),
                    trailingIcon = { Icon(PhIcons.Search, contentDescription = null) },
                )
            }
            SwitchRow(title = stringResource(R.string.route_apps_show_system), checked = showSystem, onCheckedChange = { showSystem = it })

            if (allApps == null) {
                Box(modifier = Modifier.fillMaxWidth().padding(32.dp), contentAlignment = Alignment.Center) { CircularProgressIndicator() }
            } else {
                LazyColumn(modifier = Modifier.weight(1f).fillMaxWidth(), contentPadding = PaddingValues(bottom = 24.dp)) {
                    items(filtered, key = { it.packageName }) { app ->
                        val isSelected = app.packageName in selected
                        CheckRow(
                            title = app.label,
                            subtitle = app.packageName,
                            checked = isSelected,
                            onCheckedChange = { selected = if (isSelected) selected - app.packageName else selected + app.packageName },
                        )
                    }
                }
            }
        }
    }
}

private fun loadInstalledApps(pm: PackageManager): List<AppInfo> {
    val apps = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
        pm.getInstalledApplications(PackageManager.ApplicationInfoFlags.of(0))
    } else {
        @Suppress("DEPRECATION")
        pm.getInstalledApplications(0)
    }
    return apps
        .map { AppInfo(label = it.loadLabel(pm).toString(), packageName = it.packageName, isSystem = (it.flags and ApplicationInfo.FLAG_SYSTEM) != 0) }
        .sortedBy { it.label.lowercase() }
}
