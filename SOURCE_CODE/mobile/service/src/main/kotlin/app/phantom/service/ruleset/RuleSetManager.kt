package app.phantom.service.ruleset

import app.phantom.config.RuleSetCatalog
import app.phantom.config.io.copyToLimited
import app.phantom.data.dao.RuleSetFileDao
import app.phantom.data.entity.RuleSetFileEntity
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request

/** How stale (ms) a rule-set file may be before [RuleSetManager.refreshAll]'s default re-downloads it. */
private const val DEFAULT_MAX_AGE_HOURS = 24

/**
 * Downloads and refreshes sing-box rule-set files into [dir] (spec 7.3): name -> URL comes from
 * [RuleSetCatalog]; a name missing from the catalogue is skipped, not an error. Every download
 * tries [direct] first and, on a network failure, [viaProxy] (the running tunnel) if one is
 * available. A write is atomic — a bounded stream into a unique `.tmp` file, then rename over the target — so
 * neither a truncated response nor an interrupted write can corrupt a file already in use; a
 * failed download leaves that file exactly as it was and records the error on [dao] instead.
 */
class RuleSetManager(
    private val dir: File,
    private val dao: RuleSetFileDao,
    direct: OkHttpClient,
    viaProxy: () -> OkHttpClient?,
    private val maxResponseBytes: Int = 64 * 1024 * 1024,
) {
    private val direct = direct.newBuilder().callTimeout(60, TimeUnit.SECONDS).build()
    private val viaProxy = { viaProxy()?.newBuilder()?.callTimeout(60, TimeUnit.SECONDS)?.build() }
    private val downloadMutex = Mutex()
    /**
     * Downloads every name in [names] that resolves in [RuleSetCatalog], regardless of whether a
     * file already exists for it. Returns only the ones this call actually downloaded — name ->
     * local file path — never the names that failed or weren't in the catalogue; a caller that
     * needs a rule-set's path even when this call didn't refresh it reads [dao] itself.
     */
    suspend fun ensure(names: Collection<String>): Map<String, String> = withContext(Dispatchers.IO) {
        val downloaded = mutableMapOf<String, String>()
        for (name in names) {
            val url = RuleSetCatalog.urlOf(name) ?: continue
            download(name, url)?.let { downloaded[name] = it }
        }
        downloaded
    }

    /** Re-downloads every rule-set on record older than [maxAgeHours] (or never downloaded). */
    suspend fun refreshAll(maxAgeHours: Int = DEFAULT_MAX_AGE_HOURS) = withContext(Dispatchers.IO) {
        val cutoff = System.currentTimeMillis() - maxAgeHours * 3_600_000L
        val stale = dao.observeAll().first().filter { it.downloadedAt < cutoff }
        for (file in stale) {
            val url = RuleSetCatalog.urlOf(file.name) ?: continue
            download(file.name, url)
        }
    }

    /** Serializes downloads so ensure() and refreshAll() cannot replace the same target concurrently. */
    private suspend fun download(name: String, url: String): String? = downloadMutex.withLock {
        downloadLocked(name, url)
    }

    /** Returns the new path only after a complete response has been renamed over the target. */
    private suspend fun downloadLocked(name: String, url: String): String? {
        val existing = dao.getByName(name)
        val target = File(dir, "$name.srs")
        val tmp = try {
            if (!dir.exists() && !dir.mkdirs() && !dir.exists()) throw IOException("could not create $dir")
            // A fixed "$name.srs.tmp" let concurrent managers truncate each other's downloads.
            File.createTempFile(".$name.", ".tmp", dir)
        } catch (e: IOException) {
            recordFailure(name, url, existing, e.message ?: "write failed")
            return null
        }

        val downloaded = downloadTo(direct, url, tmp) || viaProxy()?.let { downloadTo(it, url, tmp) } == true
        if (!downloaded) {
            tmp.delete()
            recordFailure(name, url, existing, "download failed")
            return null
        }

        return try {
            if (!tmp.renameTo(target)) throw IOException("could not rename ${tmp.name} to ${target.name}")
            dao.upsert(RuleSetFileEntity(name = name, url = url, localPath = target.absolutePath, downloadedAt = System.currentTimeMillis(), lastError = null))
            target.absolutePath
        } catch (e: IOException) {
            tmp.delete()
            recordFailure(name, url, existing, e.message ?: "write failed")
            null
        }
    }

    private suspend fun recordFailure(name: String, url: String, existing: RuleSetFileEntity?, error: String) {
        val base = existing ?: RuleSetFileEntity(name = name, url = url, localPath = null)
        dao.upsert(base.copy(url = url, lastError = error))
    }

    /** Streams one attempt into [target], truncating a partial direct attempt before a proxy retry. */
    private fun downloadTo(client: OkHttpClient, url: String, target: File): Boolean = try {
        client.newCall(Request.Builder().url(url).build()).execute().use { response ->
            if (!response.isSuccessful) return@use false
            val body = response.body ?: return@use false
            if (body.contentLength() > maxResponseBytes) return@use false
            FileOutputStream(target, false).use { output ->
                body.byteStream().use { input -> input.copyToLimited(output, maxResponseBytes) }
            }
            true
        }
    } catch (e: IOException) {
        false
    }
}
