package app.phantom.service

import app.phantom.config.gen.ConfigGenerator
import app.phantom.config.gen.GenerateInput
import app.phantom.config.gen.GeneratedConfig
import app.phantom.config.route.RouteSpec
import app.phantom.coreapi.ProbeOutbound
import app.phantom.service.log.Redactor
import java.net.InetAddress
import java.net.ServerSocket
import java.security.SecureRandom
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject

sealed interface VpnState {
    object Stopped : VpnState
    object Starting : VpnState
    data class Running(val serverId: Long, val autoModeId: Long?) : VpnState
    data class Failed(val message: String) : VpnState
}

/** The running core as the controller sees it. Blocking calls; errors come back as text (null = ok). */
interface CoreStarter {
    fun start(singbox: String, xray: String?): String?
    fun stop()
    fun swap(probe: ProbeOutbound, interrupt: Boolean): String?
}

/**
 * Starts, switches and stops the core (spec 10): a server change is a hot swap of
 * the `proxy` slot, anything else — a routing profile, settings, a change of
 * core kind (the set of Xray bridges differs) — a full restart.
 *
 * [gen] builds the input for a server id from the repositories (null: no such
 * server); the controller adds the rule-set files from [ruleSets], the bridge
 * port and a fresh bridge secret. Every error text passes [Redactor] before it
 * reaches [state] or [events]: Go and Xray errors can echo a link's UUID.
 */
class CoreController(
    private val core: CoreStarter,
    private val ruleSets: suspend (Collection<String>) -> Map<String, String> = { emptyMap() },
    private val events: (String) -> Unit = {},
    private val io: CoroutineDispatcher = Dispatchers.IO,
    private val gen: suspend (Long) -> GenerateInput?,
) {
    private val mutable = MutableStateFlow<VpnState>(VpnState.Stopped)
    val state: StateFlow<VpnState> = mutable.asStateFlow()

    private val lock = Mutex()
    private val random = SecureRandom()

    /** What runs now; null when stopped or started raw. */
    private var current: Session? = null

    private class Session(val serverId: Long, val autoModeId: Long?, val input: GenerateInput, val generation: Int)

    suspend fun start(serverId: Long, autoModeId: Long? = null): Result<Unit> = lock.withLock {
        startLocked(serverId, autoModeId)
    }

    /** SwapOutbound when the new server runs on the same core, a full restart otherwise or when the swap fails. */
    suspend fun switchTo(serverId: Long, reason: String): Result<Unit> = lock.withLock {
        val running = current ?: return@withLock Result.failure(IllegalStateException("VPN не запущен"))
        // A server that cannot be built leaves the running one as it is.
        val next = try {
            (gen(serverId) ?: return@withLock rejected("сервер $serverId не найден"))
                .also { ConfigGenerator.generate(it) } // WireGuard and the like: rejected here, not after a stop
        } catch (e: Exception) {
            return@withLock rejected(e.message ?: e.toString())
        }
        if (next.server.core != running.input.server.core) {
            events("switch to $serverId ($reason): core kind differs, full restart")
            return@withLock restartLocked(serverId, running.autoModeId)
        }
        val generation = running.generation + 1
        val swapError = try {
            val probe = swapProbe(next, generation)
            withContext(io) { core.swap(probe, true) }
        } catch (e: Exception) {
            e.message ?: e.toString()
        }
        if (swapError == null) {
            // V2-206: `next` is a raw gen() input whose bridgeSecret is the
            // "phantom" default; the session must keep the random secret the
            // running bridge actually uses, or the next swapProbe reuses the
            // default against a bridge started with the real one.
            current = Session(serverId, running.autoModeId,
                              next.copy(bridgeSecret = running.input.bridgeSecret), generation)
            mutable.value = VpnState.Running(serverId, running.autoModeId)
            events("switched to $serverId ($reason)")
            Result.success(Unit)
        } else {
            events("swap to $serverId failed (${Redactor.redact(swapError)}), full restart")
            restartLocked(serverId, running.autoModeId)
        }
    }

    /** Regenerates and restarts what runs (routing profile or settings changed); nothing when stopped. */
    suspend fun restart(reason: String): Result<Unit> = lock.withLock {
        val running = current ?: return@withLock Result.success(Unit)
        events("restart: $reason")
        restartLocked(running.serverId, running.autoModeId)
    }

    suspend fun stop() = lock.withLock {
        withContext(io) { core.stop() }
        current = null
        mutable.value = VpnState.Stopped
        events("stopped")
    }

    /** Test hook: runs the given configs as they are, reported as server 0. */
    internal suspend fun startRaw(singbox: String, xray: String? = null): Result<Unit> = lock.withLock {
        current = null
        mutable.value = VpnState.Starting
        val error = withContext(io) { core.start(singbox, xray) }
        if (error != null) return@withLock fail(error)
        mutable.value = VpnState.Running(0, null)
        Result.success(Unit)
    }

    private suspend fun restartLocked(serverId: Long, autoModeId: Long?): Result<Unit> {
        withContext(io) { core.stop() }
        current = null
        return startLocked(serverId, autoModeId)
    }

    private suspend fun startLocked(serverId: Long, autoModeId: Long?): Result<Unit> {
        mutable.value = VpnState.Starting
        val config: GeneratedConfig
        val input: GenerateInput
        try {
            val base = gen(serverId) ?: return fail("сервер $serverId не найден")
            val names = base.route.rules.flatMap { it.ruleSet }.distinct()
            val files = if (names.isEmpty()) emptyMap() else ruleSets(names)
            input = base.copy(ruleSetFiles = files, generation = 1, bridgeSecret = newSecret())
            config = generateWithFreePorts(input)
        } catch (e: Exception) {
            // UnsupportedServerException (WireGuard) lands here with a message meant for the user.
            return fail(e.message ?: e.toString())
        }
        config.warnings.forEach { events("config: $it") }
        val error = withContext(io) { core.start(config.singbox, config.xray) }
        if (error != null) return fail(error)
        current = Session(serverId, autoModeId, input, 1)
        mutable.value = VpnState.Running(serverId, autoModeId)
        events("started server $serverId" + (autoModeId?.let { " (auto mode $it)" } ?: ""))
        return Result.success(Unit)
    }

    /** The new server's outbound and its own Xray bridge (only its own: rule servers stay as they are). */
    private fun swapProbe(next: GenerateInput, generation: Int): ProbeOutbound {
        val alone = next.copy(
            route = RouteSpec(emptyList()),
            ruleServers = emptyMap(),
            ruleSetFiles = emptyMap(),
            generation = generation,
            bridgeSecret = current?.input?.bridgeSecret ?: newSecret(),
        )
        val config = generateWithFreePorts(alone)
        val outbound = json.parseToJsonElement(config.singbox).jsonObject["outbounds"]!!.jsonArray[0].jsonObject
        val xray = config.xray?.let { json.parseToJsonElement(it) as JsonObject }
        return ProbeOutbound(outbound, xray)
    }

    /** Generates once to learn how many bridge ports the config takes, then again on a free run of them. */
    private fun generateWithFreePorts(input: GenerateInput): GeneratedConfig {
        val first = ConfigGenerator.generate(input)
        if (first.bridgePortsUsed == 0) return first
        return ConfigGenerator.generate(input.copy(bridgePort = freePortRun(first.bridgePortsUsed)))
    }

    private fun fail(message: String): Result<Unit> {
        val redacted = Redactor.redact(message)
        mutable.value = VpnState.Failed(redacted)
        events("failed: $redacted")
        return Result.failure(CoreException(redacted))
    }

    /** A failure that does not touch what runs. */
    private fun rejected(message: String): Result<Unit> {
        val redacted = Redactor.redact(message)
        events("rejected: $redacted")
        return Result.failure(CoreException(redacted))
    }

    private fun newSecret(): String {
        val bytes = ByteArray(8)
        random.nextBytes(bytes)
        return bytes.joinToString("") { "%02x".format(it) }
    }

    /** A base port with [count] free loopback ports from it on. */
    private fun freePortRun(count: Int): Int {
        repeat(PORT_ATTEMPTS) {
            val base = PORT_MIN + random.nextInt(PORT_MAX - PORT_MIN - count)
            val held = mutableListOf<ServerSocket>()
            try {
                for (port in base until base + count) held += ServerSocket(port, 1, LOOPBACK)
                return base
            } catch (_: java.io.IOException) {
                // Taken; try another run.
            } finally {
                held.forEach { runCatching { it.close() } }
            }
        }
        error("нет свободных портов для моста Xray")
    }

    class CoreException(message: String) : Exception(message)

    private companion object {
        const val PORT_MIN = 20000
        const val PORT_MAX = 60000
        const val PORT_ATTEMPTS = 20
        val LOOPBACK: InetAddress = InetAddress.getByName("127.0.0.1")
        val json = Json
    }
}
