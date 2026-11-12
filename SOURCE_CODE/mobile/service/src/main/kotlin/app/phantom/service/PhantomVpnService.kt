package app.phantom.service

import android.app.Notification
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.net.VpnService
import android.net.ConnectivityManager
import android.net.Network
import android.os.Build
import android.util.Log
import app.phantom.auto.AutoEvent
import app.phantom.auto.AutoStartException
import app.phantom.auto.ManualWatchdog
import app.phantom.auto.RejectReason
import app.phantom.auto.describe
import app.phantom.checks.CheckRunner
import app.phantom.core.phantomcore.Phantomcore
import app.phantom.data.Selection
import app.phantom.service.log.Redactor
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.long

/**
 * The VPN (spec 10). Actions:
 * - [ACTION_START] with [EXTRA_SERVER_ID] (and [EXTRA_AUTO_MODE_ID]), or without
 *   extras — the saved selection; Always-on ([VpnService.SERVICE_INTERFACE] from the
 *   system) and a sticky restart (null intent) are starts without extras;
 * - [ACTION_STOP];
 * - [ACTION_NEXT] from the notification in auto mode (the auto mode runtime handles it);
 * - [ACTION_ATTACH_FOR_TEST]: up with the platform attached, the core not started
 *   (the instrumented test starts it through [CoreController.startRaw]).
 *
 * The service stops itself after a stop, or once the controller goes back to stopped
 * or failed, unless a start is pending; a failure stays behind as a notification.
 */
class PhantomVpnService : VpnService() {

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private lateinit var runtime: PhantomRuntime
    private lateinit var notification: VpnNotification
    private var statsJob: Job? = null
    private val gate = StopGate()
    private var autoEvents: Job? = null
    private var watchdog: Job? = null
    private var networkChange: Job? = null
    private var networkCallback: ConnectivityManager.NetworkCallback? = null

    override fun onCreate() {
        super.onCreate()
        runtime = PhantomRuntime.get(this)
        notification = VpnNotification(this)
        runtime.starter.platform = AndroidPlatform(this, getString(R.string.vpn_session))
        scope.launch { runtime.controller.state.collect { onState(it) } }
        watchNetwork()
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        gate.command(startId)
        when (intent?.action) {
            // Sent with startService: no foreground promise to keep.
            ACTION_STOP, ACTION_NEXT -> {
                if (!gate.active) {
                    stopIfIdle()
                    return START_NOT_STICKY
                }
                if (intent.action == ACTION_STOP) {
                    stopCore()
                } else {
                    launchLogged("next server") { runtime.auto?.next("button") }
                }
            }
            // SERVICE_INTERFACE: Always-on, started by the system.
            null, ACTION_START, SERVICE_INTERFACE -> {
                if (!goForeground(notification.starting())) return START_NOT_STICKY
                gate.startBegan()
                val serverId = intent?.takeIf { it.hasExtra(EXTRA_SERVER_ID) }?.getLongExtra(EXTRA_SERVER_ID, 0)
                val autoModeId = intent?.takeIf { it.hasExtra(EXTRA_AUTO_MODE_ID) }?.getLongExtra(EXTRA_AUTO_MODE_ID, 0)
                runtime.scope.launch {
                    var failure: String? = null
                    try {
                        failure = start(serverId, autoModeId)
                    } finally {
                        withContext(NonCancellable + Dispatchers.Main) {
                            gate.startEnded()
                            // Settled here, not only from the state: a repeat of the same failure is no new
                            // StateFlow value, and a stop that came while this start was pending was held back.
                            val message = failure
                            if (message != null) finishWithFailure(message) else settle()
                        }
                    }
                }
            }
            ACTION_ATTACH_FOR_TEST -> {
                if (!goForeground(notification.starting())) return START_NOT_STICKY
                gate.foreground()
            }
            else -> {
                stopIfIdle()
                return START_NOT_STICKY
            }
        }
        return START_STICKY
    }

    /** Stops the core, then the service; a start sent meanwhile keeps it (see [finish]). */
    private fun stopCore() {
        stopAuto()
        runtime.scope.launch {
            runtime.controller.stop()
            withContext(Dispatchers.Main) { settle() }
        }
    }

    /** Stops the service if the controller is no longer running anything. */
    private fun settle() {
        when (val state = runtime.controller.state.value) {
            VpnState.Stopped -> finish()
            is VpnState.Failed -> {
                // A failed restart in the middle of an auto-mode switch: the mode tries the next server first.
                val auto = runtime.auto
                if (auto != null && auto.busy.value) {
                    scope.launch {
                        auto.busy.first { !it }
                        settle()
                    }
                } else {
                    finishWithFailure(state.message)
                }
            }
            else -> Unit
        }
    }

    private fun stopIfIdle() {
        gate.idleStop()?.let { stopSelf(it) }
    }

    /** Starts an auto mode, the given server or the saved selection; returns the failure to show, null when it runs. */
    private suspend fun start(serverId: Long?, autoModeId: Long?): String? {
        withContext(Dispatchers.Main) { notification.clearFailure() }
        if (autoModeId != null) return startAuto(autoModeId)
        if (serverId != null) return startManual(serverId)
        return when (val selection = runtime.settings.selection.first()) {
            is Selection.Server -> startManual(selection.id)
            is Selection.Auto -> startAuto(selection.id)
            null -> getString(R.string.vpn_no_selection)
        }
    }

    private suspend fun startManual(serverId: Long): String? {
        stopAuto()
        return runtime.controller.start(serverId).exceptionOrNull()?.let { it.message.orEmpty() }
    }

    /** Select → start with the winner (spec 6.3); the mode then rechecks and reselects until the VPN stops. */
    private suspend fun startAuto(modeId: Long): String? {
        stopAuto()
        val bridge = AutoModeBridge(runtime, modeId)
        val name = bridge.modeName() ?: return getString(R.string.auto_mode_missing)
        val auto = bridge.createRuntime(runtime.scope)
        val events = runtime.scope.launch { auto.events.collect { onAutoEvent(it, modeId, name) } }
        runtime.auto = auto
        autoEvents = events
        val result = try {
            auto.start()
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            Result.failure(e)
        }
        if (runtime.auto !== auto) {
            // Stopped (or replaced) while it was selecting or starting: this start is void. The VPN it
            // may still have brought up goes down again, unless a newer start is on its way.
            auto.stop()
            events.cancel()
            if (withContext(Dispatchers.Main) { gate.onlyOneStartPending() }) runtime.controller.stop()
            return null
        }
        val error = result.exceptionOrNull() ?: return null
        stopAuto()
        return when (val event = (error as? AutoStartException)?.event) {
            is AutoEvent.NoneQualified ->
                if (event.rejected.values.any { it is RejectReason.CheckDeleted }) getString(R.string.auto_check_deleted, name)
                else getString(R.string.auto_none_start, name)
            is AutoEvent.CheckBroken -> getString(R.string.auto_check_broken, event.checkName)
            else -> Redactor.redact(error.message ?: error.toString())
        }
    }

    /** Runs [block] in the app scope; an error is logged, never thrown into the process. */
    private fun launchLogged(what: String, block: suspend () -> Unit): Job = runtime.scope.launch {
        try {
            block()
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            runtime.events.write(EVENT_TAG, Redactor.redact("$what failed: ${e.message ?: e}"))
        }
    }

    private fun stopAuto() {
        runtime.auto?.stop()
        runtime.auto = null
        autoEvents?.cancel()
        autoEvents = null
    }

    /** Every event goes to the event log; the ones the user must act on also become a notice while the mode runs. */
    private fun onAutoEvent(event: AutoEvent, modeId: Long, modeName: String) {
        val line = when (event) {
            is AutoEvent.Switched -> "auto: switched ${event.from} → ${event.to} (${event.reason})"
            is AutoEvent.Reselected -> "auto: reselect winner ${event.winner}, switched=${event.switched}"
            is AutoEvent.CheckBroken -> "auto: check «${event.checkName}» gives no verdicts"
            is AutoEvent.CheckRecovered -> "auto: check «${event.checkName}» works again"
            is AutoEvent.NoneQualified -> "auto: none qualified: " +
                event.rejected.entries.take(LOGGED_REJECTIONS).joinToString { "${it.key} ${it.value.describe()}" } +
                if (event.rejected.size > LOGGED_REJECTIONS) " …(${event.rejected.size})" else ""
        }
        runtime.events.write(EVENT_TAG, line)
        // A failed start reports itself through the failure notification.
        if (runtime.controller.state.value !is VpnState.Running) return
        val title = getString(R.string.auto_title)
        when (event) {
            is AutoEvent.CheckBroken -> notification.alert(title, getString(R.string.auto_check_broken, event.checkName))
            is AutoEvent.CheckRecovered -> notification.alert(title, getString(R.string.auto_check_recovered, event.checkName))
            // Opens the auto status screen (its reject-reasons table), not just the app — the
            // reasons are the point of this notice (spec 6.2, carried into task 19's dispatch).
            is AutoEvent.NoneQualified -> notification.alertAutoStatus(
                title,
                if (event.rejected.values.any { it is RejectReason.CheckDeleted }) getString(R.string.auto_check_deleted, modeName)
                else getString(R.string.auto_none_running),
                modeId,
            )
            else -> Unit
        }
    }

    /** Manual mode (spec 6.4): the check from the settings every N minutes; a failure is a notice, never a switch. */
    private fun startWatchdog(serverId: Long) {
        watchdog?.cancel()
        val dog = ManualWatchdog(runtime.coreApi, CheckRunner(runtime.coreApi, AutoModeBridge.CLOCK)) { text ->
            val redacted = Redactor.redact(text)
            runtime.events.write(WATCHDOG_TAG, "server $serverId failed $redacted")
            notification.alert(getString(R.string.watchdog_title), getString(R.string.watchdog_failed, redacted))
        }
        watchdog = launchLogged("watchdog") {
            while (true) {
                val config = runtime.settings.manualWatchdog.first()
                val checkId = config.checkId
                if (!config.enabled || checkId == null || config.intervalMin <= 0) {
                    delay(WATCHDOG_IDLE_MS)
                    continue
                }
                delay(config.intervalMin * 60_000L)
                val server = runtime.servers.getById(serverId) ?: continue
                val check = runtime.checks.getCheck(checkId) ?: continue
                val candidate = runCatching { AutoModeBridge.candidateOf(server) }.getOrNull() ?: continue
                dog.tick(candidate, AutoModeBridge.namedCheck(check))
            }
        }
    }

    /** A different default network (Wi-Fi ↔ mobile, another Wi-Fi): logged, and the auto mode reselects after 10 s of quiet. */
    private fun watchNetwork() {
        val connectivity = getSystemService(ConnectivityManager::class.java)
        val callback = object : ConnectivityManager.NetworkCallback() {
            private var last: Network? = null

            override fun onAvailable(network: Network) {
                val previous = last
                last = network
                if (previous == null || previous == network) return
                networkChange?.cancel()
                networkChange = launchLogged("network change") {
                    delay(NETWORK_DEBOUNCE_MS)
                    runtime.events.write(EVENT_TAG, "network changed")
                    runtime.auto?.reselectNow("network changed")
                }
            }
        }
        // The app is outside its own VPN: its default network is the real one.
        connectivity.registerDefaultNetworkCallback(callback)
        networkCallback = callback
    }

    private suspend fun onState(state: VpnState) {
        when (state) {
            VpnState.Starting -> gate.foreground()
            is VpnState.Running -> {
                gate.foreground()
                showRunning(state, null, null)
                startStats(state)
                if (state.autoModeId == null && state.serverId != 0L) startWatchdog(state.serverId) else watchdog?.cancel()
            }
            VpnState.Stopped -> finish()
            is VpnState.Failed -> finishWithFailure(state.message)
        }
    }

    private suspend fun showRunning(state: VpnState.Running, up: Long?, down: Long?) {
        val (server, mode) = withContext(Dispatchers.IO) {
            runtime.servers.getById(state.serverId)?.name to state.autoModeId?.let { runtime.autoModes.getById(it)?.mode?.name }
        }
        notification.update(notification.running(server, mode, up, down))
    }

    /** Speed from QueryStats every 2 s while this state lasts. */
    private fun startStats(state: VpnState.Running) {
        statsJob?.cancel()
        statsJob = scope.launch {
            var last: Pair<Long, Long>? = null
            while (isActive) {
                delay(STATS_PERIOD_MS)
                val now = withContext(Dispatchers.IO) { queryStats() } ?: continue
                last?.let { (up, down) ->
                    val seconds = STATS_PERIOD_MS / 1000
                    showRunning(state, (now.first - up).coerceAtLeast(0) / seconds, (now.second - down).coerceAtLeast(0) / seconds)
                }
                last = now
            }
        }
    }

    private fun queryStats(): Pair<Long, Long>? = runCatching {
        val stats = Json.parseToJsonElement(Phantomcore.queryStats()).jsonObject
        stats["up"]!!.jsonPrimitive.long to stats["down"]!!.jsonPrimitive.long
    }.getOrNull()

    private fun finishWithFailure(message: String) {
        if (!gate.mayFinish()) return
        notification.showFailure(message)
        finish()
    }

    /** Leaves the foreground and stops, unless [StopGate] keeps the service for a pending start. */
    private fun finish() {
        val startId = gate.finish() ?: return
        statsJob?.cancel()
        watchdog?.cancel()
        stopAuto()
        stopForeground(STOP_FOREGROUND_REMOVE)
        stopSelf(startId)
    }

    override fun onRevoke() {
        // Another VPN took over, or the user revoked the permission.
        stopCore()
    }

    override fun onDestroy() {
        scope.cancel()
        watchdog?.cancel()
        networkChange?.cancel()
        networkCallback?.let { callback -> runCatching { getSystemService(ConnectivityManager::class.java).unregisterNetworkCallback(callback) } }
        stopAuto()
        val platform = runtime.starter.platform
        runtime.starter.platform = null
        runtime.scope.launch {
            if (runtime.controller.state.value !is VpnState.Stopped) runtime.controller.stop()
            platform?.closeTun()
        }
        super.onDestroy()
    }

    /**
     * False when Android refuses the foreground (a sticky restart from the background on 12+
     * raises ForegroundServiceStartNotAllowedException, an IllegalStateException): the service stops.
     */
    private fun goForeground(shown: Notification): Boolean = try {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            startForeground(VpnNotification.ID, shown, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE)
        } else {
            startForeground(VpnNotification.ID, shown)
        }
        true
    } catch (e: IllegalStateException) {
        val message = Redactor.redact("foreground refused: ${e.message}")
        Log.w(TAG, message)
        runtime.events.write(EVENT_TAG, message)
        stopIfIdle()
        false
    }

    companion object {
        const val ACTION_START = "app.phantom.service.START"
        const val ACTION_STOP = "app.phantom.service.STOP"
        const val ACTION_NEXT = "app.phantom.service.NEXT"
        const val EXTRA_SERVER_ID = "serverId"
        const val EXTRA_AUTO_MODE_ID = "autoModeId"

        /** Brings the service up with its platform attached and nothing else: the instrumented test. */
        internal const val ACTION_ATTACH_FOR_TEST = "app.phantom.service.ATTACH_FOR_TEST"
        private const val TAG = "PhantomVpn"
        private const val EVENT_TAG = "vpn"
        private const val STATS_PERIOD_MS = 2000L
        private const val WATCHDOG_TAG = "watchdog"
        private const val WATCHDOG_IDLE_MS = 60_000L
        private const val NETWORK_DEBOUNCE_MS = 10_000L
        private const val LOGGED_REJECTIONS = 20

        /** Starts the VPN; [VpnService.prepare] must have been granted first. Without [serverId]: the saved selection. */
        fun start(context: Context, serverId: Long? = null, autoModeId: Long? = null) {
            val intent = Intent(context, PhantomVpnService::class.java).setAction(ACTION_START)
            serverId?.let { intent.putExtra(EXTRA_SERVER_ID, it) }
            autoModeId?.let { intent.putExtra(EXTRA_AUTO_MODE_ID, it) }
            context.startForegroundService(intent)
        }

        fun stop(context: Context) {
            context.startService(Intent(context, PhantomVpnService::class.java).setAction(ACTION_STOP))
        }
    }
}
