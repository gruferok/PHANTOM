package app.phantom.service.log

import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone

/**
 * Event log, spec section 11: `files/logs/events.log`, rotated at
 * [maxBytes] keeping at most [files] files total (`events.log` plus
 * `events.log.1` .. `events.log.(files - 1)`, oldest dropped first).
 *
 * Records: VPN start/stop, core errors, AutoMode switches with a reason,
 * broken-check verdicts, subscription/rule-set updates, network changes.
 * Every line is redacted before it is written.
 */
class EventLog(
    private val dir: File,
    private val maxBytes: Long = 1_048_576,
    private val files: Int = 5,
) {
    private val timestampFormat = SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss.SSS'Z'", Locale.ROOT).apply {
        timeZone = TimeZone.getTimeZone("UTC")
    }

    private val current: File
        get() = File(dir, "events.log")

    @Synchronized
    fun write(tag: String, message: String) {
        if (!dir.exists()) dir.mkdirs()
        val line = "${timestampFormat.format(Date())} [$tag] ${Redactor.redact(message)}\n"
        val lineBytes = line.toByteArray(Charsets.UTF_8).size
        if (current.exists() && current.length() + lineBytes > maxBytes) {
            rotate()
        }
        current.appendText(line, Charsets.UTF_8)
    }

    private fun rotate() {
        if (files <= 1) {
            current.delete()
            return
        }
        val last = files - 1
        val oldest = File(dir, "events.log.$last")
        if (oldest.exists()) oldest.delete()
        for (i in last - 1 downTo 1) {
            val src = File(dir, "events.log.$i")
            if (src.exists()) src.renameTo(File(dir, "events.log.${i + 1}"))
        }
        if (current.exists()) current.renameTo(File(dir, "events.log.1"))
    }
}
