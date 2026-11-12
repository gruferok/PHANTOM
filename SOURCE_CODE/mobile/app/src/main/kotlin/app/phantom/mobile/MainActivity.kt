package app.phantom.mobile

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.net.VpnService
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.enableEdgeToEdge
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.core.content.ContextCompat
import androidx.lifecycle.lifecycleScope
import app.phantom.config.io.readBytesLimited
import app.phantom.mobile.nav.NavGraph
import app.phantom.mobile.ui.theme.PhantomTheme
import app.phantom.sub.bundle.MAX_BUNDLE_JSON_BYTES
import app.phantom.service.PhantomVpnService
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * The only Activity (spec 10): sets [PhantomTheme] and the navigation graph, and holds the two
 * permission flows every screen's connect action needs but a `ViewModel` can't run itself —
 * `POST_NOTIFICATIONS` (Android 13+; the foreground VPN notification needs it) once at launch,
 * and [VpnService.prepare] consent right before a start, screen after screen resolving the same
 * saved selection [app.phantom.service.PhantomVpnService.start] already knows how to read.
 *
 * Also the target of task 14's import intent filters (`VIEW` for `phantom://…`, `VIEW`/`SEND`
 * for `text/plain` and a `*.phantom` file): [android:launchMode="singleTask"][AndroidManifest]
 * plus [onNewIntent] means an import link opened while the app is already running reaches the
 * same Activity instance, not a second one.
 */
class MainActivity : ComponentActivity() {

    private var pendingImportText by mutableStateOf<String?>(null)
    private var pendingAutoStatusId by mutableStateOf<Long?>(null)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        // Draw behind the status/navigation bars (the default on Android 15+ anyway) with light
        // icons — the theme is always dark; Scaffold/TopAppBar/NavigationBar pad for the insets.
        enableEdgeToEdge(
            statusBarStyle = SystemBarStyle.dark(android.graphics.Color.TRANSPARENT),
            navigationBarStyle = SystemBarStyle.dark(android.graphics.Color.TRANSPARENT),
        )
        val dependencies = (application as PhantomApp).dependencies
        pendingAutoStatusId = extractAutoStatusId(intent)
        // extractImportText's SEND/VIEW paths can read a whole file through the content resolver
        // (review finding: was on the main thread) — off it via lifecycleScope + Dispatchers.IO,
        // same as onNewIntent below.
        val startIntent = intent
        lifecycleScope.launch {
            pendingImportText = withContext(Dispatchers.IO) { extractImportText(startIntent) }
        }

        setContent {
            PhantomTheme {
                var pendingAutoModeId by remember { mutableStateOf<Long?>(null) }
                val vpnConsent = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
                    if (result.resultCode == RESULT_OK) {
                        val autoId = pendingAutoModeId
                        if (autoId != null) PhantomVpnService.start(this, autoModeId = autoId) else PhantomVpnService.start(this)
                    }
                    pendingAutoModeId = null
                }
                val notificationPermission = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) {}

                LaunchedEffect(Unit) {
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
                        ContextCompat.checkSelfPermission(this@MainActivity, Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED
                    ) {
                        notificationPermission.launch(Manifest.permission.POST_NOTIFICATIONS)
                    }
                }

                NavGraph(
                    dependencies = dependencies,
                    onConnect = {
                        val consent = VpnService.prepare(this)
                        if (consent == null) PhantomVpnService.start(this) else vpnConsent.launch(consent)
                    },
                    onDisconnect = { PhantomVpnService.stop(this) },
                    onStartAuto = { autoModeId ->
                        val consent = VpnService.prepare(this)
                        if (consent == null) {
                            PhantomVpnService.start(this, autoModeId = autoModeId)
                        } else {
                            pendingAutoModeId = autoModeId
                            vpnConsent.launch(consent)
                        }
                    },
                    pendingImportText = pendingImportText,
                    onPendingImportConsumed = { pendingImportText = null },
                    pendingAutoStatusId = pendingAutoStatusId,
                    onPendingAutoStatusConsumed = { pendingAutoStatusId = null },
                )
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        val autoStatusId = extractAutoStatusId(intent)
        if (autoStatusId != null) {
            pendingAutoStatusId = autoStatusId
        } else {
            lifecycleScope.launch {
                withContext(Dispatchers.IO) { extractImportText(intent) }?.let { pendingImportText = it }
            }
        }
    }

    /** `VIEW` `phantom://autostatus/<id>` — the "NoneQualified" notification's deep link
     * ([app.phantom.service.VpnNotification.alertAutoStatus]), not an import: it must never fall
     * through to [extractImportText], or the app would open the import screen with
     * "phantom://autostatus/5" as if it were a bundle link. */
    private fun extractAutoStatusId(intent: Intent?): Long? {
        val data = intent?.data ?: return null
        if (!data.scheme.equals("phantom", ignoreCase = true) || !data.host.equals("autostatus", ignoreCase = true)) return null
        return data.lastPathSegment?.toLongOrNull()
    }

    /** `VIEW` with a `phantom://…` deep link (data URI, no body to read), `SEND`/`VIEW` with
     * `text/plain` (`EXTRA_TEXT`, or the data URI's own content), or a `*.phantom` file
     * (`EXTRA_STREAM` for `SEND`, the data URI for `VIEW` — both read through the resolver, since
     * a `content://` picker Uri has no filesystem path of its own). Null when the intent isn't
     * one of these, so a normal launch/resume never spuriously reopens the import screen.
     * `phantom://autostatus/…` is handled separately by [extractAutoStatusId] and is never
     * import text, even though it shares the same scheme. */
    private fun extractImportText(intent: Intent?): String? {
        if (intent == null) return null
        val data = intent.data
        if (data != null && data.scheme.equals("phantom", ignoreCase = true)) {
            if (data.host.equals("autostatus", ignoreCase = true)) return null
            return data.toString()
        }
        when (intent.action) {
            Intent.ACTION_SEND -> {
                intent.getStringExtra(Intent.EXTRA_TEXT)?.let { return it }
                @Suppress("DEPRECATION")
                val stream = intent.getParcelableExtra<android.net.Uri>(Intent.EXTRA_STREAM)
                stream?.let { return readUri(it) }
            }
            Intent.ACTION_VIEW -> {
                data?.let { return readUri(it) }
            }
        }
        return null
    }

    private fun readUri(uri: android.net.Uri): String? = runCatching {
        contentResolver.openInputStream(uri)?.use { input ->
            input.readBytesLimited(MAX_BUNDLE_JSON_BYTES).toString(Charsets.UTF_8)
        }
    }.getOrNull()
}
