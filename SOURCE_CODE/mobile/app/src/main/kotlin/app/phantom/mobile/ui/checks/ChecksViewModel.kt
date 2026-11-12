package app.phantom.mobile.ui.checks

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.initializer
import androidx.lifecycle.viewmodel.viewModelFactory
import app.phantom.checks.CheckRunner
import app.phantom.checks.CheckTarget
import app.phantom.config.gen.ConfigGenerator
import app.phantom.coreapi.CheckOutcome
import app.phantom.coreapi.CheckRuleSpec
import app.phantom.coreapi.CheckSpec
import app.phantom.coreapi.CoreApi
import app.phantom.coreapi.HttpProbeRequest
import app.phantom.data.entity.CheckResultEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.data.repo.CheckRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.mobile.AppDependencies
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

/** Service checks list + editor (spec 8, spec 10 p.7). */
class ChecksViewModel(
    private val checks: CheckRepo,
    private val servers: ServerRepo,
    private val checkRunner: CheckRunner,
    private val coreApi: CoreApi,
) : ViewModel() {

    val list: StateFlow<List<ServiceCheckEntity>> =
        checks.observeChecks().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())

    val serversList: StateFlow<List<ServerEntity>> =
        servers.observeAll().stateIn(viewModelScope, SharingStarted.WhileSubscribed(5000), emptyList())

    suspend fun get(id: Long): ServiceCheckEntity? = checks.getCheck(id)

    fun save(entity: ServiceCheckEntity) {
        viewModelScope.launch { if (entity.id == 0L) checks.insertCheck(entity) else checks.updateCheck(entity) }
    }

    fun delete(id: Long) {
        viewModelScope.launch { checks.deleteCheck(id) }
    }

    /** Inserts [aiStudioPreset] and hands its new id back so the caller can open the editor on it. */
    fun createAiStudioPreset(onCreated: (Long) -> Unit) {
        viewModelScope.launch { onCreated(checks.insertCheck(aiStudioPreset())) }
    }

    /** "Проверить на сервере…" (spec 8): status, matched rule, first 2 KB of the body. */
    data class TestState(val loading: Boolean = false, val outcome: CheckOutcome? = null, val bodyPreview: String? = null)

    private val _test = MutableStateFlow(TestState())
    val test: StateFlow<TestState> = _test.asStateFlow()

    fun clearTest() {
        _test.value = TestState()
    }

    /** [CheckOutcome] has no response body (the core matches rules server-side and reports only
     * the verdict), so the body preview the brief asks for ("начала тела ответа") needs a
     * separate [CoreApi.httpProbe] call against the same resolved request. */
    fun testOnServer(check: ServiceCheckEntity, serverId: Long) {
        viewModelScope.launch {
            _test.value = TestState(loading = true)
            val server = servers.getById(serverId)
            val probe = server?.let { runCatching { ConfigGenerator.probeFor(it.spec) }.getOrNull() }
            if (server == null || probe == null) {
                _test.value = TestState(loading = false)
                return@launch
            }
            val spec = check.toSpec()
            val outcome = checkRunner.run(spec, check.authSapisid, check.authOrigin, CheckTarget(server.identityKey, probe))
            checks.recordResult(
                CheckResultEntity(
                    serverId = server.id, checkId = check.id, verdict = outcome.verdict.wire,
                    matchedRule = outcome.matchedRule, status = outcome.status, at = System.currentTimeMillis(),
                ),
            )
            val resolved = checkRunner.resolveHeaders(spec, check.authSapisid, check.authOrigin)
            val bodyPreview = coreApi.httpProbe(
                probe,
                HttpProbeRequest(url = resolved.url, method = resolved.method, headers = resolved.headers, body = resolved.body, timeoutMs = resolved.timeoutMs),
            ).getOrNull()?.body?.take(BODY_PREVIEW_CHARS)
            _test.value = TestState(loading = false, outcome = outcome, bodyPreview = bodyPreview)
        }
    }

    private fun ServiceCheckEntity.toSpec() = CheckSpec(
        name = name, url = url, method = method, headers = headers, body = body,
        rules = rules, defaultVerdict = defaultVerdict, timeoutMs = timeoutMs,
    )

    companion object {
        /**
         * "Создать проверку Google AI Studio" (task 16 brief): a starting point the user fills
         * their session cookie into, modelled on the desktop's `ServiceChecksRepo::BuiltinAiStudio()`
         * (`src/database/ServiceChecksRepo.cpp`) — same URL and region-blocked wording, `key` moved
         * from a header into the query string per the brief, and `API_KEY_INVALID` mapped to
         * `unknown` (never `ok`) from the start, matching the desktop's own post-fix rule set —
         * see `KnownFalseRules`, which repairs an *imported* check that still has the old mapping.
         */
        fun aiStudioPreset(): ServiceCheckEntity = ServiceCheckEntity(
            name = "Google AI Studio (session)",
            url = "https://generativelanguage.googleapis.com/v1beta/models?key=phantom-probe",
            method = "GET",
            rules = listOf(
                CheckRuleSpec(match = "body_contains", value = "User location is not supported", verdict = "region_blocked"),
                CheckRuleSpec(match = "body_contains", value = "API_KEY_INVALID", verdict = "unknown"),
                CheckRuleSpec(match = "status_equals", value = "429", verdict = "unknown"),
                CheckRuleSpec(match = "status_equals", value = "200", verdict = "ok"),
            ),
            defaultVerdict = "unknown",
            timeoutMs = 8000,
            authOrigin = "https://aistudio.google.com",
        )

        /** "Первые 2 КБ тела" (spec 8) — an approximation in chars, not bytes; fine for a preview. */
        private const val BODY_PREVIEW_CHARS = 2048

        fun factory(deps: AppDependencies) = viewModelFactory {
            initializer { ChecksViewModel(deps.checks, deps.runtime.servers, deps.checkRunner, deps.runtime.coreApi) }
        }
    }
}
