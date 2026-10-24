package app.phantom.sub.sync

import java.io.ByteArrayOutputStream
import java.io.IOException
import java.io.InputStream
import kotlin.random.Random

/**
 * PHANTOM LAN sync, v1 — the wire format, with no sockets in it and no dependencies beyond
 * the standard library, so it can be compiled and tested on its own.
 *
 * The desktop's side of the same contract is `include/sync/LanSyncProtocol.h`
 * (framing, authorization) plus `src/sync/LanSyncService.cpp` (the transport), and
 * `DOCUMENTATION/LAN_SYNC.md` is the readable version. The two implementations
 * must agree, which is why the rules that can be got wrong — the code check, the
 * size caps, where a message ends — live here as pure functions with tests rather
 * than inside the socket loops.
 *
 * The payload is the bundle the phone already imports (`BundleCodec`), so sync
 * adds a transport and no third format. Discovery's beacon is [LanSyncBeacon] next door.
 */
object LanSync {
    /** Bumped when a change would make an older peer misread a newer one. */
    const val PROTOCOL_VERSION = 1

    /** Only carries beacons; the bundle moves over an ephemeral TCP port. */
    const val DEFAULT_UDP_PORT = 39371

    /** A bundle is kilobytes; the cap stops a hostile Content-Length from allocating. */
    const val MAX_BODY_BYTES = 16 * 1024 * 1024
    const val MAX_HEADER_BYTES = 16 * 1024

    /** Value of a beacon's `app` field. Anything else on the port is not ours. */
    const val APP_TAG = "phantom-lan-sync"

    /** Header carrying the pairing code, rather than a query parameter that ends up in logs. */
    const val CODE_HEADER = "x-phantom-code"

    const val PLATFORM = "android"
}

/** A parsed request. [complete] is false while the body is still arriving. */
data class LanSyncRequest(
    val ok: Boolean = false,
    val complete: Boolean = false,
    /** Total bytes the message needs, so the server knows when to stop reading. */
    val required: Long = 0,
    val method: String = "",
    val path: String = "",
    val code: String = "",
    val body: String = "",
    val error: String = "",
)

data class LanSyncResponse(
    val ok: Boolean = false,
    val status: Int = 0,
    val body: String = "",
    val error: String = "",
)

object LanSyncProtocol {
    fun statusText(status: Int): String = when (status) {
        200 -> "OK"
        400 -> "Bad Request"
        403 -> "Forbidden"
        404 -> "Not Found"
        409 -> "Conflict"
        413 -> "Payload Too Large"
        else -> "Internal Server Error"
    }

    /**
     * Digits are extracted, at most 12 of them: a code arrives from a text field and from a
     * header, and anything else — CR/LF above all — must not reach the wire. Extraction rather
     * than rejection also means "123 456" and "123-456" match, while a value with a newline in it
     * turns into digits that cannot match a real code.
     */
    fun sanitizeCode(code: String): String = code.filter { it in '0'..'9' }.take(12)

    /** Six digits. The whole security budget of the code, which is why the window below is timed. */
    fun generateCode(random: Random = Random.Default): String = (1..6).map { random.nextInt(10) }.joinToString("")

    /**
     * Whether a request may be served: an open pairing window lets anything through for its
     * duration, otherwise the code must match exactly, and a device with no code set refuses
     * everything — "no code" is not "no need for one".
     */
    fun isAuthorized(expectedCode: String, providedCode: String, windowOpen: Boolean): Boolean {
        if (windowOpen) return true
        if (expectedCode.isEmpty()) return false
        if (expectedCode.length != providedCode.length) return false
        // Full comparison, no early exit; six digits, and the cost is nothing.
        var difference = 0
        for (i in expectedCode.indices) difference = difference or (expectedCode[i].code xor providedCode[i].code)
        return difference == 0
    }

    fun buildRequest(method: String, path: String, code: String, body: String): String {
        val safeCode = sanitizeCode(code)
        val text = StringBuilder()
        text.append(method).append(' ').append(path).append(" HTTP/1.1\r\n")
        text.append("Host: phantom\r\n")
        text.append("Connection: close\r\n")
        if (safeCode.isNotEmpty()) text.append(LanSync.CODE_HEADER).append(": ").append(safeCode).append("\r\n")
        if (method == "POST") {
            text.append("Content-Type: application/json\r\n")
            // Byte length, not character count: a bundle with non-ASCII text in it would otherwise
            // declare fewer bytes than it sends and hang the reader.
            text.append("Content-Length: ").append(body.toByteArray(Charsets.UTF_8).size).append("\r\n")
        }
        text.append("\r\n")
        if (method == "POST") text.append(body)
        return text.toString()
    }

    fun parseRequest(raw: String): LanSyncRequest = parseRequest(raw.toByteArray(Charsets.UTF_8))

    /**
     * The byte-level form: a `Content-Length` counts bytes, and a body may hold multi-byte
     * characters, so the message is measured in bytes from end to end — the same units as the
     * desktop's `ParseRequest`, which sees only a `std::string`.
     */
    fun parseRequest(bytes: ByteArray): LanSyncRequest {
        if (bytes.size > LanSync.MAX_HEADER_BYTES + LanSync.MAX_BODY_BYTES) {
            return LanSyncRequest(error = "message too large")
        }

        val headerEnd = indexOfHeaderEnd(bytes)
        if (headerEnd < 0) {
            return if (bytes.size > LanSync.MAX_HEADER_BYTES) {
                LanSyncRequest(error = "headers too large")
            } else {
                // Still buffering; the caller's timeout covers a peer that never finishes.
                LanSyncRequest()
            }
        }
        if (headerEnd > LanSync.MAX_HEADER_BYTES) return LanSyncRequest(error = "headers too large")

        val headers = String(bytes, 0, headerEnd, Charsets.UTF_8)
        val firstLine = headers.substringBefore("\r\n")
        val parts = firstLine.split(' ').filter { it.isNotEmpty() }
        if (parts.size != 3) return LanSyncRequest(error = "malformed request line")
        val method = parts[0]
        val path = parts[1]
        val version = parts[2]
        if (!version.startsWith("HTTP/1.")) return LanSyncRequest(error = "unsupported protocol version")
        if (!path.startsWith("/")) return LanSyncRequest(error = "malformed path")
        if (method != "GET" && method != "POST") return LanSyncRequest(error = "unsupported method")

        val declared = when (val length = headerValue(headers, "content-length")) {
            "" -> 0L
            else -> {
                if (length.any { it !in '0'..'9' }) return LanSyncRequest(error = "malformed content length")
                length.toLongOrNull() ?: return LanSyncRequest(error = "malformed content length")
            }
        }
        if (declared > LanSync.MAX_BODY_BYTES) return LanSyncRequest(error = "body too large")

        val bodyStart = headerEnd + 4
        val required = bodyStart.toLong() + declared
        if ((bytes.size - bodyStart).toLong() < declared) {
            // Headers are known and valid; the body is still arriving.
            return LanSyncRequest(required = required)
        }

        val body = if (declared == 0L) "" else String(bytes, bodyStart, declared.toInt(), Charsets.UTF_8)
        return LanSyncRequest(
            ok = true,
            complete = true,
            required = required,
            method = method,
            path = path,
            code = sanitizeCode(headerValue(headers, LanSync.CODE_HEADER)),
            body = body,
        )
    }

    /**
     * Reads one message from a socket: headers first, then exactly the number of body bytes the
     * headers declared. Two phases rather than re-parsing the whole buffer on every chunk, which
     * would be quadratic in the size of a body that may legally be 16 MB.
     *
     * Returns as soon as the message is complete, or with [LanSyncRequest.error] set — a closed
     * connection before the message ends included. A peer that stops sending is the caller's
     * socket timeout, not this function's business.
     */
    fun readMessage(input: InputStream): LanSyncRequest {
        val buffer = ByteArrayOutputStream()
        val chunk = ByteArray(8192)
        val limit = LanSync.MAX_HEADER_BYTES + LanSync.MAX_BODY_BYTES

        var required = -1L
        while (required < 0) {
            val count = try {
                input.read(chunk)
            } catch (e: IOException) {
                return LanSyncRequest(error = e.message ?: "read failed")
            }
            if (count < 0) return LanSyncRequest(error = "connection closed early")
            buffer.write(chunk, 0, count)
            if (buffer.size() > limit) return LanSyncRequest(error = "message too large")

            val parsed = parseRequest(buffer.toByteArray())
            when {
                parsed.error.isNotEmpty() -> return parsed
                parsed.complete -> return parsed
                // `required` is zero while the header block itself is unfinished: keep
                // reading headers rather than treating that as "no body to wait for".
                parsed.required > 0 -> required = parsed.required
            }
        }

        // The buffer only grows, so this terminates; the body is not re-parsed on the way.
        while (buffer.size() < required) {
            val count = try {
                input.read(chunk)
            } catch (e: IOException) {
                return LanSyncRequest(error = e.message ?: "read failed")
            }
            if (count < 0) return LanSyncRequest(error = "connection closed early")
            buffer.write(chunk, 0, count)
            if (buffer.size() > limit) return LanSyncRequest(error = "message too large")
        }
        return parseRequest(buffer.toByteArray())
    }

    fun buildResponse(status: Int, body: String): String {
        val bytes = body.toByteArray(Charsets.UTF_8).size
        return "HTTP/1.1 $status ${statusText(status)}\r\n" +
            "Content-Type: application/json\r\n" +
            "Content-Length: $bytes\r\n" +
            "Connection: close\r\n" +
            "\r\n" +
            body
    }

    fun parseResponse(raw: String): LanSyncResponse = parseResponse(raw.toByteArray(Charsets.UTF_8))

    fun parseResponse(bytes: ByteArray): LanSyncResponse {
        val headerEnd = indexOfHeaderEnd(bytes)
        if (headerEnd < 0) return LanSyncResponse(error = "incomplete response")

        val headers = String(bytes, 0, headerEnd, Charsets.UTF_8)
        val parts = headers.substringBefore("\r\n").split(' ').filter { it.isNotEmpty() }
        if (parts.size < 2) return LanSyncResponse(error = "malformed status line")
        if (!parts[0].startsWith("HTTP/1.")) return LanSyncResponse(error = "unsupported protocol version")
        val status = parts[1].toIntOrNull() ?: return LanSyncResponse(error = "malformed status line")

        val bodyStart = headerEnd + 4
        val length = headerValue(headers, "content-length")
        val body = if (length.isEmpty()) {
            // No length: the answer ends where the connection does.
            String(bytes, bodyStart, bytes.size - bodyStart, Charsets.UTF_8)
        } else {
            val declared = length.toIntOrNull() ?: return LanSyncResponse(error = "malformed content length")
            if (bytes.size - bodyStart < declared) return LanSyncResponse(error = "truncated body")
            String(bytes, bodyStart, declared, Charsets.UTF_8)
        }
        return LanSyncResponse(ok = true, status = status, body = body)
    }

    /** Index of the blank line that ends the headers, or -1 while they are still arriving. */
    private fun indexOfHeaderEnd(bytes: ByteArray): Int {
        for (i in 0..bytes.size - 4) {
            if (bytes[i] == '\r'.code.toByte() && bytes[i + 1] == '\n'.code.toByte() &&
                bytes[i + 2] == '\r'.code.toByte() && bytes[i + 3] == '\n'.code.toByte()
            ) {
                return i
            }
        }
        return -1
    }

    /** Case-insensitive header lookup on a raw header block. */
    fun headerValue(rawHeaders: String, name: String): String {
        val wanted = name.lowercase()
        for (line in rawHeaders.split("\r\n")) {
            val colon = line.indexOf(':')
            if (colon <= 0) continue
            if (line.substring(0, colon).trim().lowercase() != wanted) continue
            return line.substring(colon + 1).trim()
        }
        return ""
    }
}
