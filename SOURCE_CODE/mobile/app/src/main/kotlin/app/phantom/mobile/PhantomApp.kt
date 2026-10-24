package app.phantom.mobile

import android.app.Application
import app.phantom.service.PhantomRuntime
import kotlin.time.Duration.Companion.hours
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/**
 * Application entry point: builds [AppDependencies] once, then runs the hourly subscription
 * auto-update tick (spec 10 step 2, task 10 brief step 2: "автообновление подписок — корутина
 * в PhantomApp раз в час проверяет autoUpdateHours"). The tick lives in [PhantomRuntime.scope]
 * (outlives the service and any one activity per that runtime's own doc) so it keeps working
 * while the app is backgrounded, and stops only with the process.
 */
class PhantomApp : Application() {
    lateinit var dependencies: AppDependencies
        private set

    override fun onCreate() {
        super.onCreate()
        val runtime = PhantomRuntime.get(this)
        installCrashLog(runtime)
        dependencies = AppDependencies(this, runtime)
        runtime.scope.launch {
            while (isActive) {
                runCatching { updateDueSubscriptions() }
                delay(1.hours)
            }
        }
    }

    /** An uncaught exception lands in the event log («Журнал» → «События», and the shared zip)
     * with its full stack trace before the process dies, so a crash on a user's phone can be
     * diagnosed without adb. The system's own handler still runs afterwards. */
    private fun installCrashLog(runtime: PhantomRuntime) {
        val previous = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { thread, error ->
            runCatching { runtime.events.write("crash", "${thread.name}: ${error.stackTraceToString()}") }
            previous?.uncaughtException(thread, error)
        }
    }

    private suspend fun updateDueSubscriptions() {
        val updater = dependencies.subscriptionUpdater()
        val now = System.currentTimeMillis()
        for (subscription in dependencies.subscriptions.observeAll().first()) {
            if (subscription.autoUpdateHours <= 0) continue
            val dueAt = subscription.lastUpdateAt + subscription.autoUpdateHours * HOUR_MS
            if (now < dueAt) continue
            runCatching { updater.update(subscription.id) }
        }
    }

    private companion object {
        const val HOUR_MS = 3_600_000L
    }
}
