package app.phantom.mobile.nav

import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Icon
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Snackbar
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.stringResource
import androidx.navigation.NavGraph.Companion.findStartDestination
import androidx.navigation.NavHostController
import androidx.navigation.NavType
import androidx.navigation.compose.NavHost
import androidx.navigation.compose.composable
import androidx.navigation.compose.currentBackStackEntryAsState
import androidx.navigation.compose.rememberNavController
import androidx.navigation.navArgument
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.R
import app.phantom.mobile.ui.auto.AutoModeEditScreen
import app.phantom.mobile.ui.auto.AutoModesScreen
import app.phantom.mobile.ui.auto.AutoStatusScreen
import app.phantom.mobile.ui.checks.CheckEditScreen
import app.phantom.mobile.ui.checks.ChecksScreen
import app.phantom.mobile.ui.common.LocalShowMessage
import app.phantom.mobile.ui.home.HomeScreen
import app.phantom.mobile.ui.identity.IdentitiesScreen
import app.phantom.mobile.ui.identity.IdentityEditScreen
import app.phantom.mobile.ui.importer.ImportPreviewScreen
import app.phantom.mobile.ui.importer.ImportScreen
import app.phantom.mobile.ui.log.LogScreen
import app.phantom.mobile.ui.more.MoreScreen
import app.phantom.mobile.ui.route.AppPickerScreen
import app.phantom.mobile.ui.route.RouteEditScreen
import app.phantom.mobile.ui.route.RouteProfilesScreen
import app.phantom.mobile.ui.servers.ServersScreen
import app.phantom.mobile.ui.settings.SettingsScreen
import app.phantom.mobile.ui.subs.SubscriptionEditScreen
import app.phantom.mobile.ui.subs.SubscriptionsScreen
import app.phantom.mobile.ui.sync.SyncScreen
import app.phantom.mobile.ui.theme.PhIcons
import app.phantom.mobile.ui.theme.PhantomColors
import kotlinx.coroutines.launch

/** Route names — spec 10's screen list (1-8) plus the "Ещё" hub. `0L` in an `/{id}` route means "new". */
object Routes {
    const val HOME = "home"
    const val SERVERS = "servers"
    const val MORE = "more"
    const val SUBS = "subs"
    const val SUB_EDIT = "subs/{id}"
    const val IDENTITIES = "identities"
    const val IDENTITY_EDIT = "identities/{id}"
    const val ROUTE_PROFILES = "route"
    const val ROUTE_EDIT = "route/{id}"
    const val ROUTE_APPS = "route/{id}/apps"
    const val CHECKS = "checks"
    const val CHECK_EDIT = "checks/{id}"
    const val LOG = "log"
    const val SETTINGS = "settings"
    const val SYNC = "sync"
    const val IMPORT = "import"
    const val IMPORT_PREVIEW = "import/preview"
    const val AUTO_MODES = "auto"
    const val AUTO_MODE_EDIT = "auto/{id}"
    const val AUTO_STATUS = "auto/{id}/status"

    fun subEdit(id: Long) = "subs/$id"
    fun identityEdit(id: Long) = "identities/$id"
    fun routeEdit(id: Long) = "route/$id"
    fun routeApps(id: Long) = "route/$id/apps"
    fun checkEdit(id: Long) = "checks/$id"
    fun autoModeEdit(id: Long) = "auto/$id"
    fun autoStatus(id: Long) = "auto/$id/status"
}

/** A bottom-bar tab: the four places a user goes most — connect, pick a server, routing, everything else. */
private data class Tab(val route: String, val label: Int, val icon: ImageVector)

private val Tabs = listOf(
    Tab(Routes.HOME, R.string.tab_home, PhIcons.Shield),
    Tab(Routes.SERVERS, R.string.tab_servers, PhIcons.Servers),
    Tab(Routes.ROUTE_PROFILES, R.string.tab_route, PhIcons.Route),
    Tab(Routes.MORE, R.string.tab_more, PhIcons.More),
)

/** Switches to a top-level tab the way system apps do: one copy of each tab on the stack, each
 * tab's own scroll/state restored when coming back to it. */
fun NavHostController.navigateToTab(route: String) {
    navigate(route) {
        popUpTo(graph.findStartDestination().id) { saveState = true }
        launchSingleTop = true
        restoreState = true
    }
}

@Composable
fun NavGraph(
    dependencies: AppDependencies,
    onConnect: () -> Unit,
    onDisconnect: () -> Unit,
    onStartAuto: (Long) -> Unit,
    pendingImportText: String?,
    onPendingImportConsumed: () -> Unit,
    pendingAutoStatusId: Long? = null,
    onPendingAutoStatusConsumed: () -> Unit = {},
    navController: NavHostController = rememberNavController(),
) {
    val snackbar = remember { SnackbarHostState() }
    val scope = rememberCoroutineScope()
    val showMessage: (String) -> Unit = remember(snackbar, scope) {
        { message ->
            scope.launch {
                snackbar.currentSnackbarData?.dismiss()
                snackbar.showSnackbar(message)
            }
        }
    }

    val backStackEntry by navController.currentBackStackEntryAsState()
    val currentRoute = backStackEntry?.destination?.route
    val showTabs = Tabs.any { it.route == currentRoute }

    CompositionLocalProvider(LocalShowMessage provides showMessage) {
        Scaffold(
            containerColor = PhantomColors.Void,
            // Each screen draws its own top bar and status-bar inset; this outer scaffold only owns
            // the bottom tab bar and the app-wide snackbar.
            contentWindowInsets = WindowInsets(0),
            snackbarHost = {
                SnackbarHost(snackbar) { data ->
                    Snackbar(snackbarData = data, containerColor = PhantomColors.Layer, contentColor = PhantomColors.White)
                }
            },
            bottomBar = {
                if (showTabs) {
                    NavigationBar(containerColor = PhantomColors.Deep) {
                        Tabs.forEach { tab ->
                            NavigationBarItem(
                                selected = currentRoute == tab.route,
                                onClick = { if (currentRoute != tab.route) navController.navigateToTab(tab.route) },
                                icon = { Icon(imageVector = tab.icon, contentDescription = null) },
                                label = { Text(stringResource(tab.label)) },
                                colors = NavigationBarItemDefaults.colors(
                                    selectedIconColor = PhantomColors.Pink,
                                    selectedTextColor = PhantomColors.White,
                                    indicatorColor = PhantomColors.PinkDim,
                                    unselectedIconColor = PhantomColors.Gray,
                                    unselectedTextColor = PhantomColors.Gray,
                                ),
                            )
                        }
                    }
                }
            },
        ) { padding ->
            NavHost(
                navController = navController,
                startDestination = Routes.HOME,
                modifier = Modifier.padding(padding).consumeWindowInsets(padding),
            ) {
                composable(Routes.HOME) {
                    HomeScreen(nav = navController, deps = dependencies, onConnect = onConnect, onDisconnect = onDisconnect)
                }
                composable(Routes.SERVERS) { ServersScreen(nav = navController, deps = dependencies) }
                composable(Routes.MORE) { MoreScreen(nav = navController) }

                composable(Routes.SUBS) { SubscriptionsScreen(nav = navController, deps = dependencies) }
                composable(Routes.SUB_EDIT, arguments = listOf(navArgument("id") { type = NavType.LongType })) { entry ->
                    SubscriptionEditScreen(nav = navController, deps = dependencies, id = entry.arguments!!.getLong("id"))
                }

                composable(Routes.IDENTITIES) { IdentitiesScreen(nav = navController, deps = dependencies) }
                composable(Routes.IDENTITY_EDIT, arguments = listOf(navArgument("id") { type = NavType.LongType })) { entry ->
                    IdentityEditScreen(nav = navController, deps = dependencies, id = entry.arguments!!.getLong("id"))
                }

                composable(Routes.ROUTE_PROFILES) { RouteProfilesScreen(nav = navController, deps = dependencies) }
                composable(Routes.ROUTE_EDIT, arguments = listOf(navArgument("id") { type = NavType.LongType })) { entry ->
                    RouteEditScreen(nav = navController, deps = dependencies, id = entry.arguments!!.getLong("id"))
                }
                composable(Routes.ROUTE_APPS, arguments = listOf(navArgument("id") { type = NavType.LongType })) { entry ->
                    AppPickerScreen(nav = navController, deps = dependencies, id = entry.arguments!!.getLong("id"))
                }

                composable(Routes.CHECKS) { ChecksScreen(nav = navController, deps = dependencies) }
                composable(Routes.CHECK_EDIT, arguments = listOf(navArgument("id") { type = NavType.LongType })) { entry ->
                    CheckEditScreen(nav = navController, deps = dependencies, id = entry.arguments!!.getLong("id"))
                }

                composable(Routes.LOG) { LogScreen(nav = navController, deps = dependencies) }
                composable(Routes.SETTINGS) { SettingsScreen(nav = navController, deps = dependencies) }
                composable(Routes.SYNC) { SyncScreen(nav = navController, deps = dependencies) }

                composable(Routes.IMPORT) {
                    ImportScreen(nav = navController, deps = dependencies, pendingText = pendingImportText, onPendingConsumed = onPendingImportConsumed)
                }
                composable(Routes.IMPORT_PREVIEW) { ImportPreviewScreen(nav = navController, deps = dependencies) }

                composable(Routes.AUTO_MODES) {
                    AutoModesScreen(nav = navController, deps = dependencies, onStartAuto = onStartAuto, onDisconnect = onDisconnect)
                }
                composable(Routes.AUTO_MODE_EDIT, arguments = listOf(navArgument("id") { type = NavType.LongType })) { entry ->
                    AutoModeEditScreen(nav = navController, deps = dependencies, id = entry.arguments!!.getLong("id"))
                }
                composable(Routes.AUTO_STATUS, arguments = listOf(navArgument("id") { type = NavType.LongType })) { entry ->
                    AutoStatusScreen(
                        nav = navController,
                        deps = dependencies,
                        id = entry.arguments!!.getLong("id"),
                        onStartAuto = onStartAuto,
                        onDisconnect = onDisconnect,
                    )
                }
            }

            // Inside the Scaffold content, after NavHost: NavHost sets the graph while it composes, and
            // Scaffold composes its content later than NavGraph's own body (subcomposition) — navigating
            // from an effect up there could run before the graph exists and crash with "setGraph()
            // must be called first" on a cold start from a *.phantom file.
            // A cold start (or a new intent while running) via a phantom:// link / *.phantom file /
            // shared text: jump straight to the import screen, which picks pendingImportText up itself.
            LaunchedEffect(pendingImportText) {
                if (pendingImportText != null) navController.navigate(Routes.IMPORT)
            }

            // Same idea for the "NoneQualified" notification's phantom://autostatus/<id> deep link
            // (VpnNotification.alertAutoStatus): jump straight to that mode's status screen, which shows
            // the reject-reasons table (spec 6.2) instead of leaving the user to hunt for it from Servers.
            LaunchedEffect(pendingAutoStatusId) {
                val id = pendingAutoStatusId
                if (id != null) {
                    navController.navigate(Routes.autoStatus(id))
                    onPendingAutoStatusConsumed()
                }
            }
        }
    }
}
