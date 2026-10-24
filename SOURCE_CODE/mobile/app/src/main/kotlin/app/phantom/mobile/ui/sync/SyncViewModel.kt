package app.phantom.mobile.ui.sync

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import app.phantom.data.repo.SubscriptionRepo
import app.phantom.mobile.AppDependencies
import app.phantom.mobile.LanSyncIdentity
import app.phantom.sub.bundle.BundleCodec
import app.phantom.sub.bundle.BundleExporter
import app.phantom.sub.bundle.BundleImporter
import app.phantom.sub.sync.LanSyncPeer
import app.phantom.sub.sync.LanSyncService
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch

/**
 * «Синхронизация по локальной сети»: the phone's end of the LAN sync feature.
 *
 * The transport is [LanSyncService] and the payload is the bundle the importer already reads, so
 * this class only joins them to the repositories: [BundleExporter] builds what this phone offers,
 * and a bundle arriving goes through [BundleImporter.apply], which merges — it never deletes
 * anything, and receiving the same package twice changes nothing the second time.
 *
 * The service is created here, on the first visit to the screen, and stopped in [onCleared]:
 * listening while the screen is closed would hold the UDP port and a socket wake-up for a dialog
 * nobody is looking at.
 */
class SyncViewModel(
    private val identity: LanSyncIdentity,
    private val exporter: BundleExporter,
    private val importer: BundleImporter,
    private val subscriptionsRepo: SubscriptionRepo,
    /** Seam over the subscription refresh an import asks for (same shape as `ImportViewModel`). */
    private val updateSubscription: suspend (Long) -> Unit,
) : ViewModel() {

    private val _log = MutableStateFlow<List<String>>(emptyList())
    val log: StateFlow<List<String>> = _log.asStateFlow()

    private val _remoteCode = MutableStateFlow("")
    val remoteCode: StateFlow<String> = _remoteCode.asStateFlow()

    private val _deviceName = MutableStateFlow(identity.name)
    val deviceName: StateFlow<String> = _deviceName.asStateFlow()

    val service = LanSyncService(
        scope = viewModelScope,
        deviceId = identity.id,
        deviceName = identity.name,
        bundleProvider = { exportBundle() },
        bundleReceiver = { text -> receiveBundle(text) },
    )

    val peers: StateFlow<List<LanSyncPeer>> get() = service.peers
    val pairingCode: StateFlow<String> get() = service.pairingCode
    val windowSecondsLeft: StateFlow<Int> get() = service.pairingWindowSecondsLeft
    val running: StateFlow<Boolean> get() = service.isRunning

    init {
        viewModelScope.launch {
            service.log.collect { line -> append(line) }
        }
        service.start()
    }

    override fun onCleared() {
        service.stop()
        super.onCleared()
    }

    fun setName(name: String) {
        _deviceName.value = name
        identity.name = name
        service.deviceName = name
    }

    fun setRemoteCode(code: String) {
        // Digits only, exactly as the protocol's own SanitizeCode does, so a pasted "123 456" works.
        val clean = code.filter { it in '0'..'9' }.take(12)
        _remoteCode.value = clean
        service.remoteCode = clean
    }

    fun regenerateCode() = service.regenerateCode()

    fun allowForTwoMinutes() = service.openPairingWindow(120)

    fun addPeer(host: String, portText: String) {
        service.addPeerByAddress(host, portText.trim().toIntOrNull() ?: 0)
    }

    fun pull(peerId: String) = service.pull(peerId)

    fun push(peerId: String) = service.push(peerId)

    /** This phone's configuration as the JSON body of a sync. */
    private suspend fun exportBundle(): String? = try {
        BundleCodec.encodeJson(exporter.export())
    } catch (e: CancellationException) {
        throw e
    } catch (e: Exception) {
        append("Не удалось собрать пакет: ${e.message}")
        null
    }

    /** Applies a bundle a peer sent, and returns the one line the screen shows for it. */
    private suspend fun receiveBundle(text: String): String {
        val bundle = BundleCodec.decode(text).getOrElse { return "Пакет не разобран: ${it.message}" }
        val preview = try {
            importer.apply(bundle)
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            return "Пакет не применён: ${e.message}"
        }

        // A subscription that just arrived has no servers yet — the package carries URLs, not the
        // profiles behind them — so it is fetched now, as the import screen does after a package.
        val touched = (preview.newSubs + preview.replacedSubs).toSet()
        if (touched.isNotEmpty()) {
            for (sub in subscriptionsRepo.observeAll().first().filter { it.name in touched }) {
                runCatching { updateSubscription(sub.id) }
            }
        }

        return buildString {
            append("Принято: ")
            append(count(preview.newSubs.size, preview.replacedSubs.size, "подписка", "подписки", "подписок"))
            append(", ")
            append(count(preview.newChecks.size, preview.replacedChecks.size, "проверка", "проверки", "проверок"))
            append(", ")
            append(count(preview.newRoutes.size, preview.replacedRoutes.size, "профиль", "профиля", "профилей"))
            if (preview.warnings.isNotEmpty()) append("; замечаний: ${preview.warnings.size}")
        }
    }

    /** «2 подписки, 1 обновлена» — counts with Russian plurals, which no `%d` format can do. */
    private fun count(added: Int, replaced: Int, one: String, few: String, many: String): String {
        fun plural(n: Int): String {
            val mod100 = n % 100
            return when {
                mod100 in 11..14 -> many
                n % 10 == 1 -> one
                n % 10 in 2..4 -> few
                else -> many
            }
        }
        val addedText = if (added == 0) "" else "$added ${plural(added)}"
        val replacedText = if (replaced == 0) "" else "$replaced обновл."
        return listOf(addedText, replacedText).filter { it.isNotEmpty() }.joinToString(" + ").ifEmpty { "без изменений" }
    }

    private fun append(line: String) {
        _log.value = (_log.value + line).takeLast(MAX_LOG_LINES)
    }

    companion object {
        private const val MAX_LOG_LINES = 200

        fun factory(deps: AppDependencies) = viewModelFactory {
            initializer {
                SyncViewModel(
                    identity = deps.syncIdentity,
                    exporter = deps.bundleExporter,
                    importer = deps.bundleImporter,
                    subscriptionsRepo = deps.subscriptions,
                    updateSubscription = { id -> deps.subscriptionUpdater().update(id) },
                )
            }
        }
    }
}
