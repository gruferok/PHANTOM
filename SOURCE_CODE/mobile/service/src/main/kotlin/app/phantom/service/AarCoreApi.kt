package app.phantom.service

import android.util.Log
import app.phantom.core.phantomcore.LogSink
import app.phantom.core.phantomcore.Phantomcore
import app.phantom.coreapi.CheckOutcome
import app.phantom.coreapi.CheckSpec
import app.phantom.coreapi.CoreApi
import app.phantom.coreapi.HttpProbeRequest
import app.phantom.coreapi.HttpProbeResponse
import app.phantom.coreapi.ProbeOutbound
import app.phantom.coreapi.SpeedResult
import app.phantom.coreapi.Verdict
import app.phantom.service.log.CoreLogBuffer
import app.phantom.service.log.Redactor
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.int
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.long
import kotlinx.serialization.json.put

/** [CoreApi] on the gomobile core. Blocking Go calls run on [Dispatchers.IO]; error texts are redacted. */
class AarCoreApi : CoreApi {
    private val json = Json { ignoreUnknownKeys = true }

    override suspend fun urlTest(probe: ProbeOutbound, url: String, timeoutMs: Int): Result<Int> = call {
        Phantomcore.urlTest(probeJson(probe), url, timeoutMs)
    }

    override suspend fun httpProbe(probe: ProbeOutbound, request: HttpProbeRequest): Result<HttpProbeResponse> = call {
        val out = Phantomcore.httpProbe(probeJson(probe), json.encodeToString(HttpProbeRequest.serializer(), request))
        json.decodeFromString(HttpProbeResponse.serializer(), out)
    }

    override suspend fun serviceCheck(probe: ProbeOutbound, check: CheckSpec): Result<CheckOutcome> = call {
        val out = json.parseToJsonElement(
            Phantomcore.serviceCheck(probeJson(probe), json.encodeToString(CheckSpec.serializer(), check)),
        ).jsonObject
        CheckOutcome(
            verdict = Verdict.of(out["verdict"]?.jsonPrimitive?.contentOrNull ?: ""),
            matchedRule = out["matchedRule"]?.jsonPrimitive?.contentOrNull ?: "",
            status = out["status"]?.jsonPrimitive?.int ?: 0,
            error = out["error"]?.jsonPrimitive?.contentOrNull?.takeIf { it.isNotEmpty() }?.let(Redactor::redact),
        )
    }

    override suspend fun speedTest(probe: ProbeOutbound, url: String, timeoutMs: Int): Result<SpeedResult> = call {
        val out = json.parseToJsonElement(Phantomcore.speedTest(probeJson(probe), url, timeoutMs)).jsonObject
        SpeedResult(dlBps = out["dlBps"]!!.jsonPrimitive.long, ulBps = out["ulBps"]!!.jsonPrimitive.long)
    }

    override suspend fun swapOutbound(probe: ProbeOutbound, interrupt: Boolean): Result<Unit> = call {
        Phantomcore.swapOutbound(probeJson(probe), interrupt)
    }

    private suspend fun <T> call(block: () -> T): Result<T> = withContext(Dispatchers.IO) {
        try {
            Result.success(block())
        } catch (e: Exception) {
            Result.failure(CoreController.CoreException(Redactor.redact(e.message ?: e.toString())))
        }
    }

    internal companion object {
        /** The core's probe format: {"outbound", "xray", "detour"}. [ProbeOutbound.key] stays on
         * this side. `detour` is omitted unless it was asked for, so an old core and a new app
         * still agree on the plain probe. */
        fun probeJson(probe: ProbeOutbound): String = buildJsonObject {
            put("outbound", probe.outbound)
            put("xray", probe.xray ?: JsonNull)
            probe.detour?.let { put("detour", it) }
        }.toString()
    }
}

/**
 * [CoreStarter] on the gomobile core. The VPN service attaches its
 * [AndroidPlatform] while it runs; starting without one is an error, not a crash.
 * [cacheFile] is where sing-box keeps `experimental.cache_file`: the core's
 * working directory is not writable on Android.
 */
class AarCoreStarter(private val logs: LogSink, private val cacheFile: String) : CoreStarter {
    @Volatile
    var platform: AndroidPlatform? = null

    override fun start(singbox: String, xray: String?): String? {
        val platform = platform ?: return "VPN-сервис не запущен"
        return try {
            Phantomcore.start(withCacheFile(singbox), xray.orEmpty(), platform, logs)
            null
        } catch (e: Exception) {
            platform.closeTun()
            e.message ?: e.toString()
        }
    }

    override fun stop() {
        try {
            Phantomcore.stop()
        } catch (e: Exception) {
            Log.w(TAG, Redactor.redact("stop: ${e.message}"))
        }
        platform?.closeTun()
    }

    override fun swap(probe: ProbeOutbound, interrupt: Boolean): String? = try {
        Phantomcore.swapOutbound(AarCoreApi.probeJson(probe), interrupt)
        null
    } catch (e: Exception) {
        e.message ?: e.toString()
    }

    /** Points an enabled `experimental.cache_file` without a path at [cacheFile]. */
    private fun withCacheFile(singbox: String): String {
        val root = Json.parseToJsonElement(singbox).jsonObject
        val experimental = root["experimental"]?.jsonObject ?: return singbox
        val cache = experimental["cache_file"]?.jsonObject ?: return singbox
        if ("path" in cache) return singbox
        val patchedCache = JsonObject(cache + ("path" to JsonPrimitive(cacheFile)))
        val patchedExperimental = JsonObject(experimental + ("cache_file" to patchedCache))
        return JsonObject(root + ("experimental" to patchedExperimental)).toString()
    }

    private companion object {
        const val TAG = "PhantomCore"
    }
}

/** Core log lines into logcat and the [CoreLogBuffer] (which redacts them). */
class CoreLogSink(private val buffer: CoreLogBuffer) : LogSink {
    override fun log(level: Int, line: String) {
        buffer.append(line)
        val priority = when (level) {
            Phantomcore.LogLevelPanic, Phantomcore.LogLevelFatal, Phantomcore.LogLevelError -> Log.ERROR
            Phantomcore.LogLevelWarn -> Log.WARN
            Phantomcore.LogLevelInfo -> Log.INFO
            else -> Log.DEBUG
        }
        Log.println(priority, TAG, Redactor.redact(line))
    }

    private companion object {
        const val TAG = "PhantomCore"
    }
}
