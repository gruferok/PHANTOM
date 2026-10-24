package app.phantom.mobile.debug

import android.net.VpnService
import android.os.Bundle
import android.util.Log
import androidx.activity.ComponentActivity
import androidx.activity.result.contract.ActivityResultContracts
import androidx.lifecycle.lifecycleScope
import app.phantom.config.IdentityKey
import app.phantom.config.parse.LinkParser
import app.phantom.config.parse.ParseResult
import app.phantom.data.Selection
import app.phantom.data.entity.ServerEntity
import app.phantom.service.PhantomRuntime
import app.phantom.service.PhantomVpnService
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch

/**
 * Debug builds only: the real VPN service from one link, through adb.
 *
 *   adb shell am start -n app.phantom.mobile/.debug.DebugConnectActivity --es link "'<vless://…>'"
 *   adb shell am start -n app.phantom.mobile/.debug.DebugConnectActivity --ez stop true
 *
 * The link becomes a hand-added server (reused when it is already there), the
 * selection points at it, and the service starts it with the active routing profile.
 */
class DebugConnectActivity : ComponentActivity() {

    private var serverId: Long? = null

    private val consent = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        if (VpnService.prepare(this) == null) serverId?.let { PhantomVpnService.start(this, it) }
        finish()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (intent.getBooleanExtra(EXTRA_STOP, false)) {
            PhantomVpnService.stop(this)
            finish()
            return
        }
        val link = intent.getStringExtra(EXTRA_LINK)
        val parsed = link?.let { LinkParser.parse(it.trim()) } as? ParseResult.Ok
        if (parsed == null) {
            Log.e(TAG, "no link, or the link does not parse")
            finish()
            return
        }
        lifecycleScope.launch {
            val runtime = PhantomRuntime.get(this@DebugConnectActivity)
            val key = IdentityKey.of(parsed.spec)
            val id = runtime.servers.observeAll().first().firstOrNull { it.subscriptionId == null && it.identityKey == key }?.id
                ?: runtime.servers.insert(ServerEntity(subscriptionId = null, name = parsed.spec.name, link = parsed.link, spec = parsed.spec, identityKey = key))
            runtime.settings.setSelection(Selection.Server(id))
            serverId = id
            val prepare = VpnService.prepare(this@DebugConnectActivity)
            if (prepare == null) {
                PhantomVpnService.start(this@DebugConnectActivity, id)
                finish()
            } else {
                consent.launch(prepare)
            }
        }
    }

    private companion object {
        const val TAG = "PhantomDebug"
        const val EXTRA_LINK = "link"
        const val EXTRA_STOP = "stop"
    }
}
