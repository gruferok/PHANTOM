package app.phantom.config.io

import java.io.ByteArrayOutputStream
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream

/**
 * Copies at most [maxBytes] bytes, throwing instead of buffering an unbounded response.
 * The copy is deliberately streaming: callers can enforce a limit even when Content-Length is
 * absent or wrong, and file downloads need not hold the whole payload in memory.
 */
fun InputStream.copyToLimited(output: OutputStream, maxBytes: Int): Long {
    require(maxBytes >= 0) { "maxBytes must not be negative" }
    val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
    var total = 0L
    while (true) {
        // Read one extra byte so a stream exactly at the limit is accepted but a larger one is
        // rejected without waiting for EOF or allocating maxBytes + 1 up front.
        val remaining = maxBytes - total
        val allowed = if (remaining < buffer.size) (remaining + 1).toInt() else buffer.size
        val count = read(buffer, 0, allowed)
        if (count < 0) return total
        total += count
        if (total > maxBytes) throw IOException("input exceeds $maxBytes bytes")
        output.write(buffer, 0, count)
    }
}

/** Reads a bounded byte array; unlike InputStream.readBytes(), never grows without a limit. */
fun InputStream.readBytesLimited(maxBytes: Int): ByteArray {
    val output = ByteArrayOutputStream(minOf(maxBytes, DEFAULT_BUFFER_SIZE))
    copyToLimited(output, maxBytes)
    return output.toByteArray()
}
