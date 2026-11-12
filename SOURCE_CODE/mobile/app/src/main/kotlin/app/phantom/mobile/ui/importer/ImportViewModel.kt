package app.phantom.mobile.ui.importer

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import app.phantom.config.IdentityKey
import app.phantom.config.parse.LinkParser
import app.phantom.config.parse.ParseResult
import app.phantom.config.route.RouteSpec
import app.phantom.data.entity.RouteProfileEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.data.repo.RouteRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.data.repo.SubscriptionRepo
import app.phantom.mobile.AppDependencies
import app.phantom.sub.bundle.Bundle
import app.phantom.sub.bundle.BundleImporter
import app.phantom.sub.bundle.BundleRouteProfile
import app.phantom.sub.bundle.ImportPreview
import app.phantom.sub.link.LinkImport
import app.phantom.sub.link.LinkImporter
import app.phantom.sub.link.RemoteRouteEntry
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.launch

/** What pasted/scanned/opened text turns out to be, once classified — spec 9.1, task 14. */
sealed interface ImportUiState {
    data object Idle : ImportUiState
    data class BundlePreview(val bundle: Bundle, val preview: ImportPreview, val isSingleRoute: Boolean) : ImportUiState
    data class SubConfirm(val url: String, val name: String?) : ImportUiState
    data class RemoteRoutesConfirm(val entries: List<RemoteRouteEntry>) : ImportUiState
    data class ServersConfirm(val links: List<String>, val parsedCount: Int) : ImportUiState
    data class Error(val reason: String) : ImportUiState
    data class Applied(val preview: ImportPreview) : ImportUiState
}

/**
 * Classifies pasted/scanned/opened text via [LinkImporter] and applies whatever it turns out to
 * be (spec 9.1, task 14). A single `phantom://route/…` profile reuses [BundleImporter] by
 * wrapping it in a one-profile [Bundle] — same match-by-name/preview/apply/transaction behaviour
 * a bundle's own route profiles get, no second code path needed.
 *
 * [updateSubscription]/[updateRemoteRoute]/[ensureRuleSets] are functional seams over
 * `SubscriptionUpdater`/`RemoteRouteUpdater`/`RuleSetManager` (matching the same pattern
 * `RouteViewModel.ensureRuleSets` and `CoreController.ruleSets` already use) rather than those
 * concrete, network-touching classes taken directly: a test can hand this a counting lambda
 * without needing a real `OkHttpClient`/`SubscriptionFetcher` call to actually complete.
 *
 * Carried instructions (task 14 brief): [LinkImport.RemoteRoutes] creates one
 * [RouteProfileEntity] per entry (`remoteUrl`, `autoUpdate = true`, name from the entry) and
 * fetches it immediately; after a bundle/route apply, every subscription the bundle touched is
 * refreshed and every rule-set its route profiles reference is downloaded — the desktop's own
 * "Экспорт на телефон" bundles carry subscriptions whose servers don't exist locally yet, so
 * nothing works until they update.
 */
class ImportViewModel(
    private val bundleImporter: BundleImporter,
    private val subscriptions: SubscriptionRepo,
    private val servers: ServerRepo,
    private val routes: RouteRepo,
    private val updateSubscription: suspend (Long) -> Unit,
    private val updateRemoteRoute: suspend (Long) -> Unit,
    private val ensureRuleSets: suspend (Collection<String>) -> Map<String, String>,
) : ViewModel() {

    private val _state = MutableStateFlow<ImportUiState>(ImportUiState.Idle)
    val state: StateFlow<ImportUiState> = _state.asStateFlow()

    /** QR codes only carry up to ~2953 bytes (alphanumeric, error-correction L) — the brief's own
     * limit for "use a file instead". Checked here so [QrScanner] and a huge clipboard paste share
     * one rule. */
    fun tooLargeForQr(text: String): Boolean = text.toByteArray(Charsets.UTF_8).size > MAX_QR_BYTES

    /** [onClassified] fires once, right after this specific call's result lands in [state] — the
     * caller (a click handler, the pending-intent effect) uses it to navigate to the preview
     * screen exactly when *it* produced a new state, not whenever [state] merely happens to be
     * non-[ImportUiState.Idle] at recomposition time. That distinction is what keeps a back-press
     * out of the preview screen (spec — the "import trap" fix): the old
     * `LaunchedEffect(state) { if (state !is Idle) navigate() }` re-fired on every re-entry to
     * `ImportScreen`, including the one right after `reset()`+`popBackStack()`, because at that
     * point `state` had already been reset to `Idle`... but if a caller ever *forgot* to call
     * `reset()`, the old code would re-navigate on the stale non-Idle value with no way back. This
     * shape makes that class of bug impossible: nothing here reacts to `state`'s value on its own. */
    fun onText(text: String, onClassified: () -> Unit = {}) {
        viewModelScope.launch {
            _state.value = try {
                classify(text)
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                // A broken file or a database error must end up on the preview screen as an
                // error, never as an app crash.
                ImportUiState.Error(e.message ?: e::class.java.simpleName)
            }
            onClassified()
        }
    }

    private suspend fun classify(text: String): ImportUiState =
        when (val import = LinkImporter.classify(text)) {
            is LinkImport.Bundle -> ImportUiState.BundlePreview(import.b, bundleImporter.preview(import.b), isSingleRoute = false)
            is LinkImport.Sub -> ImportUiState.SubConfirm(import.url, import.name)
            is LinkImport.Route -> {
                val wrapped = wrapRoute(import.profile)
                ImportUiState.BundlePreview(wrapped, bundleImporter.preview(wrapped), isSingleRoute = true)
            }
            is LinkImport.RemoteRoutes -> ImportUiState.RemoteRoutesConfirm(import.entries)
            is LinkImport.Servers -> ImportUiState.ServersConfirm(import.links, import.links.count { LinkParser.parse(it) is ParseResult.Ok })
            is LinkImport.Unknown -> ImportUiState.Error(import.reason)
        }

    private var applying = false

    fun confirm() {
        val current = _state.value
        // A double tap on "Импортировать" must not run the import twice.
        if (applying) return
        applying = true
        viewModelScope.launch {
            try {
                apply(current)
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                _state.value = ImportUiState.Error(e.message ?: e::class.java.simpleName)
            } finally {
                applying = false
            }
        }
    }

    private suspend fun apply(current: ImportUiState) {
        when (current) {
            is ImportUiState.BundlePreview -> {
                val preview = bundleImporter.apply(current.bundle)
                afterBundleApply(current.bundle)
                _state.value = ImportUiState.Applied(preview)
            }
            is ImportUiState.SubConfirm -> {
                val id = subscriptions.insert(SubscriptionEntity(name = current.name?.ifBlank { null } ?: hostOf(current.url), url = current.url))
                runCatching { updateSubscription(id) }
                _state.value = ImportUiState.Applied(EMPTY_PREVIEW)
            }
            is ImportUiState.RemoteRoutesConfirm -> {
                // Skip URLs already imported: a retry after a partial failure must not duplicate
                // the profiles that made it in before the error.
                val known = routes.observeAll().first().mapNotNull { it.remoteUrl }.toMutableSet()
                for (entry in current.entries) {
                    if (!known.add(entry.url)) continue
                    val id = routes.insert(RouteProfileEntity(name = entry.name, route = RouteSpec(emptyList()), remoteUrl = entry.url, autoUpdate = true))
                    runCatching { updateRemoteRoute(id) }
                }
                _state.value = ImportUiState.Applied(EMPTY_PREVIEW)
            }
            is ImportUiState.ServersConfirm -> {
                applyServers(current.links)
                _state.value = ImportUiState.Applied(EMPTY_PREVIEW)
            }
            else -> Unit
        }
    }

    fun reset() {
        _state.value = ImportUiState.Idle
    }

    private suspend fun applyServers(links: List<String>) {
        val existingByKey = servers.observeAll().first().filter { it.subscriptionId == null }.associateBy { it.identityKey }.toMutableMap()
        for (link in links) {
            val parsed = LinkParser.parse(link) as? ParseResult.Ok ?: continue
            val key = IdentityKey.of(parsed.spec)
            val existing = existingByKey[key]
            val stored = if (existing != null) {
                existing.copy(name = parsed.spec.name, link = link, spec = parsed.spec).also { servers.update(it) }
            } else {
                val entity = ServerEntity(subscriptionId = null, name = parsed.spec.name, link = link, spec = parsed.spec, identityKey = key)
                entity.copy(id = servers.insert(entity))
            }
            // The unique(subscriptionId, identityKey) SQLite index does not deduplicate NULL
            // subscription ids, so repeated links in one paste must update this in-call map too.
            existingByKey[key] = stored
        }
    }

    /** Spec 9.1 "После импорта: обновить подписки, скачать rule-set". */
    private suspend fun afterBundleApply(bundle: Bundle) {
        if (bundle.subscriptions.isNotEmpty()) {
            val urls = bundle.subscriptions.map { it.url }.toSet()
            for (sub in subscriptions.observeAll().first().filter { it.url in urls }) {
                runCatching { updateSubscription(sub.id) }
            }
        }
        val ruleSetNames = bundle.routeProfiles.flatMap { it.rules }.flatMap { it.ruleSet }.distinct()
        if (ruleSetNames.isNotEmpty()) runCatching { ensureRuleSets(ruleSetNames) }
    }

    private fun wrapRoute(profile: BundleRouteProfile) = Bundle(version = 1, exportedAt = "", routeProfiles = listOf(profile))

    private fun hostOf(url: String): String = runCatching { java.net.URI(url).host }.getOrNull() ?: url

    companion object {
        private const val MAX_QR_BYTES = 2953
        private val EMPTY_PREVIEW = ImportPreview(emptyList(), emptyList(), emptyList(), emptyList(), emptyList(), emptyList(), emptyList())

        fun factory(deps: AppDependencies) = viewModelFactory {
            initializer {
                ImportViewModel(
                    bundleImporter = deps.bundleImporter,
                    subscriptions = deps.subscriptions,
                    servers = deps.runtime.servers,
                    routes = deps.runtime.routes,
                    updateSubscription = { id -> deps.subscriptionUpdater().update(id) },
                    updateRemoteRoute = { id -> deps.remoteRouteUpdater.update(id) },
                    ensureRuleSets = { names -> deps.runtime.ruleSetManager.ensure(names) },
                )
            }
        }
    }
}
