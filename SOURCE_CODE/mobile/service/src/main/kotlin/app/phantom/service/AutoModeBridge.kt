package app.phantom.service

import app.phantom.auto.AutoInput
import app.phantom.auto.AutoRuntime
import app.phantom.auto.CachedExit
import app.phantom.auto.Candidate
import app.phantom.auto.NamedCheck
import app.phantom.auto.ProbeRecord
import app.phantom.auto.RejectReason
import app.phantom.auto.Selector
import app.phantom.auto.Switcher
import app.phantom.checks.CheckRunner
import app.phantom.config.gen.ConfigGenerator
import app.phantom.config.gen.UnsupportedServerException
import app.phantom.coreapi.CheckSpec
import app.phantom.data.entity.CheckResultEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.service.log.Redactor
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.flow.first

/**
 * The data side of an auto mode: what [AutoRuntime] loads (the mode, the servers of its sources as
 * [Candidate]s, its checks), where its measurements go (ServerEntity, CheckResultEntity), and how it
 * moves the VPN ([CoreController]).
 */
internal class AutoModeBridge(private val runtime: PhantomRuntime, private val modeId: Long) : Switcher {

    override suspend fun switchTo(serverId: Long, reason: String): Result<Unit> = runtime.controller.switchTo(serverId, reason)

    override suspend fun startWith(serverId: Long): Result<Unit> = runtime.controller.start(serverId, modeId)

    override fun vpnUp(): Boolean = runtime.controller.state.value.let { it is VpnState.Running || it == VpnState.Starting }

    suspend fun createRuntime(scope: CoroutineScope): AutoRuntime {
        val runner = CheckRunner(runtime.coreApi, CLOCK)
        val selector = Selector(runtime.coreApi, runner, CLOCK, runtime.settings.testUrl.first(), Selector.DEFAULT_SPEED_URL)
        return AutoRuntime(
            selector, this, { load() }, scope, CLOCK,
            record = { record(it) },
            errors = { runtime.events.write(EVENT_TAG, Redactor.redact("auto: ${it.message ?: it}")) },
        )
    }

    suspend fun modeName(): String? = runtime.autoModes.getById(modeId)?.mode?.name

    suspend fun load(): AutoInput {
        val mode = runtime.autoModes.getById(modeId)?.mode ?: error("авторежим $modeId не найден")
        val keys = mode.sourceServerKeys.toSet()
        val subscriptions = mode.sourceSubscriptionIds.toSet()
        val sources = runtime.servers.observeAll().first()
            .filter { (it.subscriptionId != null && it.subscriptionId in subscriptions) || it.identityKey in keys }
        val candidates = mutableListOf<Candidate>()
        val unusable = linkedMapOf<Long, RejectReason>()
        for (server in sources) {
            try {
                candidates += candidateOf(server)
            } catch (e: UnsupportedServerException) {
                unusable[server.id] = RejectReason.Unsupported(e.message.orEmpty())
            }
        }
        val checks = mode.requiredCheckIds.mapNotNull { runtime.checks.getCheck(it) }.map(::namedCheck)
        return AutoInput(mode, candidates, checks, unusable)
    }

    /** Measurements into the server rows and check results; a freshly probed exit keeps the next recheck off the trace page. */
    suspend fun record(records: List<ProbeRecord>) {
        for (r in records) {
            val server = runtime.servers.getById(r.serverId) ?: continue
            var updated = server
            r.latencyMs?.let { updated = updated.copy(latencyMs = it, latencyAt = r.at) }
            r.exit?.let { updated = updated.copy(exitCountry = it.country, exitIp = it.ip, exitAt = it.at) }
            r.speed?.let { updated = updated.copy(dlBps = it.dlBps, ulBps = it.ulBps, speedAt = r.at) }
            if (updated != server) runtime.servers.update(updated)
            for ((checkId, verdict) in r.checks) {
                runtime.checks.recordResult(CheckResultEntity(r.serverId, checkId, verdict.wire, matchedRule = "", status = 0, at = r.at))
            }
        }
    }

    companion object {
        private const val EVENT_TAG = "auto"

        val CLOCK: () -> Long = System::currentTimeMillis

        /** @throws UnsupportedServerException for a server type the generator cannot build. */
        fun candidateOf(server: ServerEntity): Candidate {
            val exit = server.exitCountry?.takeIf { server.exitAt > 0 }?.let { CachedExit(it, server.exitIp.orEmpty(), server.exitAt) }
            return Candidate(server.id, server.identityKey, server.name, ConfigGenerator.probeFor(server.spec), exit)
        }

        fun namedCheck(check: ServiceCheckEntity) = NamedCheck(
            id = check.id,
            spec = CheckSpec(
                name = check.name,
                url = check.url,
                method = check.method,
                headers = check.headers,
                body = check.body,
                rules = check.rules,
                defaultVerdict = check.defaultVerdict,
                timeoutMs = check.timeoutMs,
            ),
            sapisid = check.authSapisid,
            origin = check.authOrigin,
        )
    }
}
