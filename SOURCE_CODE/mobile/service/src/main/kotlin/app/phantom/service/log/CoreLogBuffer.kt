package app.phantom.service.log

/**
 * Ring buffer of the last [capacity] core log lines (sing-box/Xray),
 * spec section 11 — backs the "Ядро" tab of the log screen and the
 * shared zip. Every line is redacted before it is stored.
 *
 * Wiring a real `LogSink` (from the `.aar`, once it exists) to call
 * [append] is task 20 step 2, not part of this class.
 */
class CoreLogBuffer(private val capacity: Int = 5000) {
    private val lines = ArrayDeque<String>(capacity)

    @Synchronized
    fun append(line: String) {
        if (lines.size >= capacity) lines.removeFirst()
        lines.addLast(Redactor.redact(line))
    }

    @Synchronized
    fun snapshot(): List<String> = lines.toList()

    @Synchronized
    fun clear() = lines.clear()
}
