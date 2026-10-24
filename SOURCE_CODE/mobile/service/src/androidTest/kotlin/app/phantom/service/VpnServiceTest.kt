package app.phantom.service

import android.app.Notification
import android.app.NotificationManager
import android.content.Intent
import android.net.VpnService
import android.os.Build
import android.os.ParcelFileDescriptor
import app.phantom.config.IdentityKey
import app.phantom.config.parse.LinkParser
import app.phantom.config.parse.ParseResult
import app.phantom.coreapi.auto.AutoModeConfig
import app.phantom.data.Selection
import app.phantom.data.entity.AutoModeEntity
import app.phantom.data.entity.ServerEntity
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import kotlinx.coroutines.withTimeoutOrNull
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith

/**
 * The real service and core bring a tun up and down. The VPN consent is given the way
 * mobile/AGENTS.md describes, `appops set <package> ACTIVATE_VPN allow`, from the test itself:
 * the test APK (app.phantom.service.test) is installed just before the run.
 */
@RunWith(AndroidJUnit4::class)
class VpnServiceTest {
    private val context = InstrumentationRegistry.getInstrumentation().targetContext

    // Everything goes out directly: the test needs no server, only the tun, the core and the platform.
    private val directConfig = """
        {
          "log": {"level": "info"},
          "dns": {"servers": [{"type": "local", "tag": "local"}], "final": "local"},
          "inbounds": [{"type": "tun", "tag": "tun-in", "address": ["172.19.0.1/30"], "mtu": 1500,
                        "auto_route": true, "stack": "mixed", "exclude_package": ["${context.packageName}"]}],
          "outbounds": [{"type": "direct", "tag": "direct"}],
          "route": {"rules": [{"action": "sniff"}, {"protocol": "dns", "action": "hijack-dns"}],
                    "final": "direct", "auto_detect_interface": true, "default_domain_resolver": "local"},
          "experimental": {"cache_file": {"enabled": true}}
        }
    """.trimIndent()

    @Before fun allowVpn() {
        shell("appops set ${context.packageName} ACTIVATE_VPN allow")
        // The foreground notification is checked below; Android 13+ hides it without this.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) shell("pm grant ${context.packageName} android.permission.POST_NOTIFICATIONS")
        // prepare() also makes this package the VPN owner: without it establish() is refused.
        assertNull("VPN consent missing: adb shell appops set ${context.packageName} ACTIVATE_VPN allow", VpnService.prepare(context))
    }

    private fun shell(command: String) {
        val out = InstrumentationRegistry.getInstrumentation().uiAutomation.executeShellCommand(command)
        // Read to the end: the command has run once its output is closed.
        ParcelFileDescriptor.AutoCloseInputStream(out).use { it.readBytes() }
    }

    @Test fun directConfigRunsAndStops() = runBlocking {
        val runtime = PhantomRuntime.get(context)

        // Up with its platform attached, the core not started.
        context.startForegroundService(Intent(context, PhantomVpnService::class.java).setAction(PhantomVpnService.ACTION_ATTACH_FOR_TEST))
        withTimeout(10_000) { while (runtime.starter.platform == null) delay(50) }

        val result = runtime.controller.startRaw(directConfig)
        assertTrue("start failed: ${result.exceptionOrNull()?.message}", result.isSuccess)
        withTimeout(10_000) { runtime.controller.state.first { it is VpnState.Running } }

        runtime.controller.stop()
        assertEquals(VpnState.Stopped, runtime.controller.state.value)
        // The service stops itself once the controller has stopped.
        withTimeout(10_000) { while (runtime.starter.platform != null) delay(50) }
    }

    /** A fixture server (example.com: the core starts, nothing needs to answer), saved as the selection. */
    private suspend fun savedServer(runtime: PhantomRuntime): Long {
        val link = "vless://00000000-0000-0000-0000-000000000001@a.example.com:443?type=tcp&security=reality&sni=a.example.com&fp=chrome&pbk=AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA&sid=0123abcd&flow=xtls-rprx-vision#Name"
        val parsed = LinkParser.parse(link) as ParseResult.Ok
        val id = runtime.servers.insert(ServerEntity(subscriptionId = null, name = parsed.spec.name, link = parsed.link, spec = parsed.spec, identityKey = IdentityKey.of(parsed.spec) + System.nanoTime()))
        runtime.settings.setSelection(Selection.Server(id))
        return id
    }

    private suspend fun awaitServiceDown(runtime: PhantomRuntime) {
        withTimeout(10_000) { runtime.controller.state.first { it == VpnState.Stopped } }
        withTimeout(10_000) { while (runtime.starter.platform != null) delay(50) }
    }

    @Test fun alwaysOnIntentStartsTheSavedSelection() = runBlocking {
        val runtime = PhantomRuntime.get(context)
        val id = savedServer(runtime)

        // What the system sends for Always-on.
        context.startForegroundService(Intent(context, PhantomVpnService::class.java).setAction(VpnService.SERVICE_INTERFACE))
        val state = withTimeout(10_000) { runtime.controller.state.first { it is VpnState.Running || it is VpnState.Failed } }
        assertEquals(VpnState.Running(id, null), state)

        PhantomVpnService.stop(context)
        awaitServiceDown(runtime)
    }

    @Test fun startRightAfterStopKeepsTheServiceUp() = runBlocking {
        val runtime = PhantomRuntime.get(context)
        val id = savedServer(runtime)
        PhantomVpnService.start(context, id)
        withTimeout(10_000) { runtime.controller.state.first { it is VpnState.Running } }

        // The stop finishes while the start is already on its way: the service must stay for it.
        val seen = java.util.Collections.synchronizedList(mutableListOf<VpnState>())
        val watch = launch(Dispatchers.Unconfined) { runtime.controller.state.collect { seen += it } }
        PhantomVpnService.stop(context)
        PhantomVpnService.start(context, id)
        // Past the stop and the second start: it runs, or the service took it down with it.
        // Normally Stopped is seen; a conflated flow may skip it, which is no reason to fail.
        withTimeoutOrNull(20_000) { while (seen.none { it == VpnState.Stopped }) delay(20) }
        withTimeout(20_000) { while (runtime.controller.state.value == VpnState.Stopped || runtime.controller.state.value == VpnState.Starting) delay(20) }
        delay(1_500)
        watch.cancel()
        assertEquals(VpnState.Running(id, null), runtime.controller.state.value)
        assertNotNull("the service went down under a pending start", runtime.starter.platform)
        val shown = context.getSystemService(NotificationManager::class.java).activeNotifications.firstOrNull { it.id == VpnNotification.ID }
        assertTrue("the service left the foreground under a pending start: " + context.getSystemService(NotificationManager::class.java).activeNotifications.joinToString { "${it.id}/${it.notification.flags}" }, shown != null && shown.notification.flags and Notification.FLAG_FOREGROUND_SERVICE != 0)

        PhantomVpnService.stop(context)
        awaitServiceDown(runtime)
    }

    @Test fun autoSelectionWithNothingQualifiedDoesNotStartAndSaysWhy() = runBlocking {
        val runtime = PhantomRuntime.get(context)
        val serverId = savedServer(runtime)
        val key = runtime.servers.getById(serverId)!!.identityKey
        // a.example.com answers nothing: the ping stage rejects it.
        val modeId = runtime.autoModes.insert(AutoModeEntity(mode = AutoModeConfig(name = "тест", sourceServerKeys = listOf(key))))
        runtime.settings.setSelection(Selection.Auto(modeId))
        val manager = context.getSystemService(NotificationManager::class.java)
        manager.cancelAll()

        PhantomVpnService.start(context)
        val failure = withTimeout(30_000) {
            var text: String? = null
            while (text == null) {
                delay(100)
                text = manager.activeNotifications.firstOrNull { it.id != VpnNotification.ID }
                    ?.notification?.extras?.getCharSequence(Notification.EXTRA_TEXT)?.toString()
            }
            text
        }
        assertEquals(context.getString(R.string.auto_none_start, "тест"), failure)
        assertEquals(VpnState.Stopped, runtime.controller.state.value)
        assertNull(runtime.auto)
        withTimeout(10_000) { while (runtime.starter.platform != null) delay(50) }
    }
}
