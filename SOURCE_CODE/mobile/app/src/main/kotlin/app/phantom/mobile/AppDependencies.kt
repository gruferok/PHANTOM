package app.phantom.mobile

import android.content.Context
import app.phantom.checks.CheckRunner
import app.phantom.data.dao.RuleSetFileDao
import app.phantom.data.repo.CheckRepo
import app.phantom.data.repo.IdentityRepo
import app.phantom.data.repo.RoomCheckRepo
import app.phantom.data.repo.RoomIdentityRepo
import app.phantom.data.repo.RoomServerCheckStatsRepo
import app.phantom.data.repo.RoomSubscriptionRepo
import app.phantom.data.repo.RoomTransactionRunner
import app.phantom.data.repo.ServerCheckStatsRepo
import app.phantom.data.repo.SubscriptionRepo
import app.phantom.data.repo.TransactionRunner
import app.phantom.service.PhantomRuntime
import app.phantom.sub.SubscriptionUpdater
import app.phantom.sub.bundle.BundleExporter
import app.phantom.sub.bundle.BundleImporter
import app.phantom.sub.fetch.SubscriptionFetcher
import app.phantom.sub.route.RemoteRouteUpdater
import kotlinx.coroutines.flow.first
import okhttp3.OkHttpClient

/**
 * Repositories and services [PhantomRuntime] doesn't itself expose (subscriptions, identities,
 * service checks, rule-set files — spec 5.1), plus the app-only helpers the UI needs
 * (subscription updater, check runner). One instance per process, built once in
 * [PhantomApp.onCreate]; every ViewModel factory pulls from here rather than opening its own
 * database handle or `OkHttpClient`.
 */
class AppDependencies(context: Context, val runtime: PhantomRuntime) {
    val subscriptions: SubscriptionRepo = RoomSubscriptionRepo(runtime.database.subscriptions())
    val identities: IdentityRepo = RoomIdentityRepo(runtime.database.identities())
    val checks: CheckRepo = RoomCheckRepo(runtime.database.serviceChecks(), runtime.database.checkResults())
    val ruleSetFiles: RuleSetFileDao = runtime.database.ruleSetFiles()
    val serverCheckStats: ServerCheckStatsRepo = RoomServerCheckStatsRepo(runtime.database.serverCheckStats())

    /** See [SettingsAccess]'s doc: the interface every ViewModel depends on instead of [PhantomRuntime.settings]. */
    val settings: SettingsAccess = StoreSettingsAccess(runtime.settings)

    private val httpClient = OkHttpClient()
    private val fetcher = SubscriptionFetcher(httpClient)

    /** [CoreApi] calls sign SAPISIDHASH per call, so the runner only needs a wall clock. */
    val checkRunner = CheckRunner(runtime.coreApi) { System.currentTimeMillis() }

    private val transactionRunner: TransactionRunner = RoomTransactionRunner(runtime.database)

    /** Imports a bundle/single route profile (spec 9.1, task 14): matches by URL (subscriptions)
     * or name (checks, route profiles), atomic via [transactionRunner]. */
    val bundleImporter = BundleImporter(
        identityRepo = identities,
        subscriptionRepo = subscriptions,
        serverRepo = runtime.servers,
        routeRepo = runtime.routes,
        checkRepo = checks,
        runner = transactionRunner,
        setActiveRoute = { settings.setActiveRoute(it) },
    )

    /** Writes this phone's configuration for LAN sync — the mirror of [bundleImporter]. */
    val bundleExporter = BundleExporter(
        identityRepo = identities,
        subscriptionRepo = subscriptions,
        serverRepo = runtime.servers,
        routeRepo = runtime.routes,
        checkRepo = checks,
        activeRouteId = { settings.activeRouteId.first() },
    )

    /** The name and id LAN sync announces; kept in their own preferences, not in settings. */
    val syncIdentity = LanSyncIdentity(context.getSharedPreferences("lan_sync", Context.MODE_PRIVATE))

    /** `phantom://remoteroute/…` entries (spec 9.1): downloads and parses a remote profile's body. */
    val remoteRouteUpdater = RemoteRouteUpdater(httpClient, runtime.routes)

    /** Fresh each time: cheap (holds only references), and picks up the current device HWID/version. */
    suspend fun subscriptionUpdater(): SubscriptionUpdater = SubscriptionUpdater(
        subscriptionRepo = subscriptions,
        serverRepo = runtime.servers,
        identityRepo = identities,
        fetcher = fetcher,
        device = runtime.deviceDefaults(),
    )
}
