package app.phantom.service.log

import android.content.Context
import android.net.Uri
import androidx.core.content.FileProvider
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

/**
 * Bundles the event log ([EventLog], `files/logs/events.log*`) and a
 * [CoreLogBuffer] snapshot into one zip for "Поделиться логом"
 * (spec section 11). Every line is redacted again here — on top of the
 * redaction already applied when it was written/appended — so nothing
 * shared can ever contain a secret even if a future call site forgets to
 * redact.
 *
 * The returned [Uri] is a `content://` Uri from [FileProvider] (never a
 * plain `file://` Uri: targetSdk 36 throws `FileUriExposedException` the
 * moment such an Uri leaves the app in a share [android.content.Intent]).
 * `:app`'s manifest declares the matching `<provider>` with authority
 * `"${applicationId}.fileprovider"` and a `file_paths.xml` covering
 * `logs-export/` under the cache dir — [Context.getPackageName] is the
 * running app's applicationId, so the authority is derived from it rather
 * than hardcoded here.
 */
object LogExporter {
    private const val EVENTS_DIR_NAME = "logs"
    private const val EXPORT_DIR_NAME = "logs-export"

    /** How many of the most recent exported zips to keep in the cache dir. */
    private const val MAX_EXPORTS_KEPT = 5

    private fun fileStamp() = SimpleDateFormat("yyyyMMdd-HHmmss", Locale.ROOT).apply {
        timeZone = TimeZone.getTimeZone("UTC")
    }.format(Date())

    fun zip(context: Context, coreLog: CoreLogBuffer): Uri {
        val exportDir = File(context.cacheDir, EXPORT_DIR_NAME).apply { mkdirs() }
        pruneOldExports(exportDir)
        val zipFile = File(exportDir, "phantom-log-${fileStamp()}.zip")

        ZipOutputStream(zipFile.outputStream()).use { zip ->
            val eventsDir = File(context.filesDir, EVENTS_DIR_NAME)
            eventsDir.listFiles { f -> f.isFile && f.name.startsWith("events.log") }
                ?.sortedBy { it.name }
                ?.forEach { file -> zip.writeRedactedEntry("events/${file.name}", file.readText(Charsets.UTF_8)) }

            zip.writeRedactedEntry("core.log", coreLog.snapshot().joinToString("\n"))
        }

        return FileProvider.getUriForFile(context, "${context.packageName}.fileprovider", zipFile)
    }

    /**
     * Every "share logs" tap leaves another zip in the cache dir, and nothing
     * else ever removed them: a support session over days grew without bound
     * until Android decided to reclaim the whole cache. Keep the newest few
     * (the stamps sort lexicographically, so name order is time order) and
     * drop the rest.
     */
    private fun pruneOldExports(exportDir: File) {
        val zips = exportDir.listFiles { f -> f.isFile && f.name.endsWith(".zip") }
            ?.sortedBy { it.name }
            ?: return
        if (zips.size < MAX_EXPORTS_KEPT) return
        zips.dropLast(MAX_EXPORTS_KEPT - 1).forEach { file ->
            runCatching { file.delete() }
        }
    }

    private fun ZipOutputStream.writeRedactedEntry(name: String, content: String) {
        val redacted = content.lineSequence().joinToString("\n") { Redactor.redact(it) }
        putNextEntry(ZipEntry(name))
        write(redacted.toByteArray(Charsets.UTF_8))
        closeEntry()
    }
}
