package app.phantom.service

import android.content.Context
import android.os.Build
import androidx.room.Room
import app.phantom.auto.AutoRuntime
import app.phantom.config.gen.CoreSettings
import app.phantom.config.gen.GenerateInput
import app.phantom.config.model.ServerSpec
import app.phantom.config.route.RouteSpec
import app.phantom.core.phantomcore.Phantomcore
import app.phantom.coreapi.CoreApi
import app.phantom.data.PhantomDatabase
import app.phantom.data.SettingsStore
import app.phantom.data.repo.AutoModeRepo
import app.phantom.data.repo.CheckRepo
import app.phantom.data.repo.RoomCheckRepo
import app.phantom.data.repo.RoomAutoModeRepo
import app.phantom.data.repo.RoomMarkerRepo
import app.phantom.data.repo.RoomRouteRepo
import app.phantom.data.repo.RoomServerRepo
import app.phantom.data.repo.RouteRepo
import app.phantom.data.repo.MarkerRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.service.log.CoreLogBuffer
import app.phantom.service.log.EventLog
import app.phantom.service.log.Redactor
import app.phantom.service.ruleset.RuleSetManager
import app.phantom.sub.identity.DeviceDefaults
import app.phantom.sub.identity.buildDeviceDefaults
import java.io.File
import kotlin.time.Duration.Companion.hours
import kotlinx.coroutines.CoroutineExceptionHandler
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import okhttp3.OkHttpClient

/**
 * The process-wide pieces the VPN service, the tile and the UI share: one
 * database, one [CoreController] over one core, the logs. The service may be
 * started by the system (Always-on) with no UI, so it builds these itself.
 */
class PhantomRuntime private constructor(context: Context) {
    private val app = context.applicationContext

    val database: PhantomDatabase = Room.databaseBuilder(app, PhantomDatabase::class.java, DATABASE_NAME)
        .addMigrations(PhantomDatabase.MIGRATION_1_2, PhantomDatabase.MIGRATION_2_3)
        .build()
    val settings = SettingsStore(app)
    val servers: ServerRepo = RoomServerRepo(database.servers())
    val routes: RouteRepo = RoomRouteRepo(database.routeProfiles())
    val autoModes: AutoModeRepo = RoomAutoModeRepo(database.autoModes())
    val checks: CheckRepo = RoomCheckRepo(database.serviceChecks(), database.checkResults())
    val markers: MarkerRepo = RoomMarkerRepo(database.serverMarkers())

    val coreLog = CoreLogBuffer()
    val events = EventLog(File(app.filesDir, "logs"))

    /** Outlives the service: stopping the core must finish after onDestroy. */
    val scope = CoroutineScope(
        SupervisorJob() + Dispatchers.Default + CoroutineExceptionHandler { _, e ->
            // Last line of defence: an error in background work is logged, never a crash.
            events.write(EVENT_TAG, Redactor.redact("background failure: ${e.message ?: e}"))
        },
    )

    internal val starter = AarCoreStarter(CoreLogSink(coreLog), File(app.filesDir, "cache.db").path)

    val coreApi: CoreApi = AarCoreApi()

    /** No `viaProxy` yet: the generated config has no local SOCKS/HTTP inbound another OkHttpClient
     * could dial through, only the tun (spec 7.2) — same simplification `:app`'s SubscriptionFetcher
     * wiring already made. A rule-set download just tries direct and, off-tunnel, that is what
     * "direct" means here too. */
    val ruleSetManager = RuleSetManager(File(app.filesDir, "rulesets"), database.ruleSetFiles(), OkHttpClient()) { null }

    val controller = CoreController(
        starter,
        ruleSets = { names -> ruleSetManager.ensure(names) },
        events = { events.write(EVENT_TAG, it) },
    ) { generateInput(it) }

    /** The auto mode that drives the VPN now; null in manual mode or when stopped. Set by the service. */
    @Volatile
    var auto: AutoRuntime? = null
        internal set

    init {
        // Before any start or probe: every box resolves `local` (server domains) through Android.
        Phantomcore.setLocalDNSTransport(LocalResolver())
        watchRuleSetRefresh()
    }

    /** Re-downloads stale rule-sets once a day, but only while the VPN is actually running
     * (spec 10 p.5 "daily refresh, cheap"): no point spending data/battery on it while the
     * tunnel — and so the very rule-sets it refreshes — aren't in use. Cancelled the moment the
     * VPN stops so a still-running timer never fires network work into a torn-down process. */
    private fun watchRuleSetRefresh() {
        var refreshJob: Job? = null
        scope.launch {
            controller.state.collect { state ->
                if (state is VpnState.Running) {
                    if (refreshJob?.isActive != true) {
                        refreshJob = scope.launch {
                            while (isActive) {
                                delay(RULE_SET_REFRESH_INTERVAL)
                                runCatching { ruleSetManager.refreshAll() }
                            }
                        }
                    }
                } else {
                    refreshJob?.cancel()
                    refreshJob = null
                }
            }
        }
    }

    /** What subscriptions send for fields their identity inherits (spec 5.1). */
    suspend fun deviceDefaults(): DeviceDefaults = buildDeviceDefaults(
        versionName = app.packageManager.getPackageInfo(app.packageName, 0).versionName.orEmpty(),
        hwid = settings.installHwid(),
        osRelease = Build.VERSION.RELEASE,
        manufacturer = Build.MANUFACTURER,
        model = Build.MODEL,
    )

    private suspend fun generateInput(serverId: Long): GenerateInput? {
        val server = servers.getById(serverId) ?: return null
        val route = settings.activeRouteId.first()?.let { routes.getById(it) }?.route ?: RouteSpec(emptyList())
        val ruleServers = mutableMapOf<Long, ServerSpec>()
        for (rule in route.rules) {
            if (!rule.outbound.startsWith(RULE_SERVER_PREFIX)) continue
            val id = rule.outbound.removePrefix(RULE_SERVER_PREFIX).toLongOrNull()
            if (id != null && id !in ruleServers) servers.getById(id)?.let { ruleServers[id] = it.spec }
        }
        val coreSettings = CoreSettings(
            mtu = settings.mtu.first(),
            remoteDns = settings.remoteDns.first(),
            ipv6 = settings.ipv6.first(),
        )
        return GenerateInput(
            server = server.spec,
            route = route,
            settings = coreSettings,
            ruleSetFiles = emptyMap(),
            ruleServers = ruleServers,
            ownPackage = app.packageName,
        )
    }

    companion object {
        const val DATABASE_NAME = "phantom.db"
        private const val EVENT_TAG = "vpn"
        private const val RULE_SERVER_PREFIX = "server:"
        private val RULE_SET_REFRESH_INTERVAL = 24.hours

        @Volatile
        private var instance: PhantomRuntime? = null

        fun get(context: Context): PhantomRuntime =
            instance ?: synchronized(this) { instance ?: PhantomRuntime(context).also { instance = it } }
    }
}
