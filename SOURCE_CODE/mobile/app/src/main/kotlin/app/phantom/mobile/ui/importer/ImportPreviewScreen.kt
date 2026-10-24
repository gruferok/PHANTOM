package app.phantom.mobile.ui.importer

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.nav.Routes
import app.phantom.mobile.ui.common.PhScreen
import app.phantom.mobile.ui.common.SectionHeader
import app.phantom.mobile.ui.theme.BannerTone
import app.phantom.mobile.ui.theme.IconTile
import app.phantom.mobile.ui.theme.InfoBanner
import app.phantom.mobile.ui.theme.PhButton
import app.phantom.mobile.ui.theme.PhButtonKind
import app.phantom.mobile.ui.theme.PhCard
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhantomColors
import app.phantom.mobile.ui.theme.PhantomType

/** What [ImportViewModel.state] resolved to (spec 9.1): what will be added/replaced, warnings,
 * and a single confirm action pinned to the bottom — shares [ImportScreen]'s ViewModel via the
 * `import` back-stack entry, the same pattern task 12's route editor/app picker use. */
@Composable
fun ImportPreviewScreen(
    nav: NavHostController,
    deps: AppDependencies,
) {
    val entry = remember { nav.getBackStackEntry(Routes.IMPORT) }
    val vm: ImportViewModel = viewModel(viewModelStoreOwner = entry, factory = ImportViewModel.factory(deps))
    val state by vm.state.collectAsStateWithLifecycle()

    // The "import trap" fix (review finding): this screen shares its ViewModel with ImportScreen
    // via the IMPORT back-stack entry, so a bad paste or a changed mind must not leave that
    // ViewModel stuck on Error/*Confirm/BundlePreview when the user leaves — the next visit to
    // ImportScreen would otherwise see a stale non-Idle state. reset() on the way out covers both
    // exits: the back arrow in PhScreen (goBack, a direct call) and the system back gesture/button
    // (BackHandler — NavHost pops the back stack on its own for that path, bypassing PhScreen's
    // onBack entirely unless intercepted here).
    val goBack: () -> Unit = {
        vm.reset()
        nav.popBackStack()
    }
    BackHandler(onBack = goBack)

    val s = state
    PhScreen(
        title = stringResource(R.string.import_preview_title),
        onBack = goBack,
        bottomBar = {
            val full = Modifier.fillMaxWidth()
            when (s) {
                is ImportUiState.BundlePreview -> PhButton(text = stringResource(R.string.import_do_import), onClick = vm::confirm, modifier = full)
                is ImportUiState.SubConfirm, is ImportUiState.RemoteRoutesConfirm ->
                    PhButton(text = stringResource(R.string.import_add), onClick = vm::confirm, modifier = full)
                is ImportUiState.ServersConfirm ->
                    PhButton(text = stringResource(R.string.import_add), enabled = s.parsedCount > 0, onClick = vm::confirm, modifier = full)
                is ImportUiState.Error -> PhButton(text = stringResource(R.string.import_try_again), kind = PhButtonKind.Outlined, onClick = goBack, modifier = full)
                is ImportUiState.Applied ->
                    PhButton(text = stringResource(R.string.import_finish), onClick = { nav.popBackStack(Routes.HOME, inclusive = false) }, modifier = full)
                ImportUiState.Idle -> Unit
            }
        },
    ) {
        Column(modifier = Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp)) {
            when (s) {
                is ImportUiState.BundlePreview -> {
                    Header(
                        icon = if (s.isSingleRoute) PhIcons.Route else PhIcons.Download,
                        title = if (s.isSingleRoute) stringResource(R.string.import_route_title) else stringResource(R.string.import_bundle_title),
                        text = stringResource(R.string.import_bundle_hint),
                    )
                    ImportPreviewSummary(s.preview)
                    if (s.preview.warnings.isNotEmpty()) {
                        SectionHeader(text = stringResource(R.string.import_warnings))
                        s.preview.warnings.forEach { w ->
                            InfoBanner(text = w, tone = BannerTone.WARNING, maxLines = 4)
                            Spacer(Modifier.height(8.dp))
                        }
                    }
                }
                is ImportUiState.SubConfirm -> {
                    Header(icon = PhIcons.Subscriptions, title = stringResource(R.string.import_add_subscription_title), text = stringResource(R.string.import_add_subscription_hint))
                    PhCard {
                        s.name?.let { Text(text = it, style = MaterialTheme.typography.titleMedium, maxLines = 2, overflow = TextOverflow.Ellipsis) }
                        Text(text = s.url, style = PhantomType.code, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 3, overflow = TextOverflow.Ellipsis)
                    }
                }
                is ImportUiState.RemoteRoutesConfirm -> {
                    Header(icon = PhIcons.Route, title = stringResource(R.string.import_remote_routes_title, s.entries.size), text = stringResource(R.string.import_remote_routes_hint))
                    PhCard {
                        s.entries.forEach { entry -> Text(text = entry.name, style = MaterialTheme.typography.bodyLarge, maxLines = 1, overflow = TextOverflow.Ellipsis) }
                    }
                }
                is ImportUiState.ServersConfirm -> {
                    Header(
                        icon = PhIcons.Servers,
                        title = stringResource(R.string.import_servers_title, s.links.size),
                        text = stringResource(R.string.import_servers_parsed, s.parsedCount, s.links.size),
                    )
                    if (s.parsedCount < s.links.size) {
                        InfoBanner(text = stringResource(R.string.import_servers_some_skipped), tone = BannerTone.WARNING)
                    }
                }
                is ImportUiState.Error -> {
                    Header(icon = PhIcons.Error, title = stringResource(R.string.import_error_badge), text = stringResource(R.string.import_error_hint), tint = PhantomColors.Red)
                    InfoBanner(text = s.reason, tone = BannerTone.ERROR, maxLines = 6)
                }
                is ImportUiState.Applied -> {
                    Header(icon = PhIcons.CheckCircle, title = stringResource(R.string.import_done_badge), text = stringResource(R.string.import_done_hint), tint = PhantomColors.GreenLive)
                    ImportPreviewSummary(s.preview)
                }
                ImportUiState.Idle -> Unit
            }
            Spacer(Modifier.height(24.dp))
        }
    }
}

@Composable
private fun Header(icon: ImageVector, title: String, text: String, tint: Color = PhantomColors.Pink) {
    Column(modifier = Modifier.fillMaxWidth().padding(vertical = 16.dp), horizontalAlignment = Alignment.CenterHorizontally) {
        IconTile(icon = icon, tint = tint, size = 64)
        Spacer(Modifier.height(14.dp))
        Text(text = title, style = MaterialTheme.typography.titleLarge, textAlign = TextAlign.Center)
        Spacer(Modifier.height(4.dp))
        Text(text = text, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant, textAlign = TextAlign.Center)
    }
}

@Composable
private fun ImportPreviewSummary(preview: app.phantom.sub.bundle.ImportPreview) {
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        PreviewGroup(stringResource(R.string.import_subs_new), preview.newSubs, PhIcons.Subscriptions, replaced = false)
        PreviewGroup(stringResource(R.string.import_subs_replaced), preview.replacedSubs, PhIcons.Subscriptions, replaced = true)
        PreviewGroup(stringResource(R.string.import_checks_new), preview.newChecks, PhIcons.FactCheck, replaced = false)
        PreviewGroup(stringResource(R.string.import_checks_replaced), preview.replacedChecks, PhIcons.FactCheck, replaced = true)
        PreviewGroup(stringResource(R.string.import_routes_new), preview.newRoutes, PhIcons.Route, replaced = false)
        PreviewGroup(stringResource(R.string.import_routes_replaced), preview.replacedRoutes, PhIcons.Route, replaced = true)
    }
}

/** One kind of item the import adds or replaces: a count and the first few names. Replacements
 * are yellow — they overwrite something the user already has. */
@Composable
private fun PreviewGroup(label: String, names: List<String>, icon: ImageVector, replaced: Boolean) {
    if (names.isEmpty()) return
    PhCard {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            IconTile(icon = icon, tint = if (replaced) PhantomColors.Yellow else PhantomColors.GreenLive, size = 36)
            Text(text = "$label: ${names.size}", style = MaterialTheme.typography.titleSmall)
        }
        Spacer(Modifier.height(8.dp))
        names.take(5).forEach { n -> Text(text = "• $n", style = MaterialTheme.typography.bodyMedium, maxLines = 1, overflow = TextOverflow.Ellipsis) }
        if (names.size > 5) {
            Text(
                text = stringResource(R.string.import_and_more, names.size - 5),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}
