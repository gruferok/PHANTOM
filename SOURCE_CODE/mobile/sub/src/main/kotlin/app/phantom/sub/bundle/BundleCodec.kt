package app.phantom.sub.bundle

import app.phantom.config.io.readBytesLimited
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.util.Base64
import java.util.zip.GZIPInputStream
import java.util.zip.GZIPOutputStream
import kotlinx.serialization.SerializationException
import kotlinx.serialization.json.Json

/** The version this build reads; a package with a higher `version` predates support for it. */
private const val SUPPORTED_VERSION = 1

private const val DEEP_LINK_PREFIX = "phantom://bundle/"

// A deep link can arrive from any exported VIEW intent. Keep a small compressed payload from
// expanding without bound in memory; genuine PC exports are JSON documents far below this cap.
const val MAX_BUNDLE_JSON_BYTES = 16 * 1024 * 1024

/** Thrown (wrapped in [Result.failure]) when a bundle's `version` is newer than this app supports (spec 9.1). */
class UnsupportedBundleVersionException(message: String) : Exception(message)

private val bundleJson = Json { ignoreUnknownKeys = true }

/**
 * Reads and writes the phantom bundle format (spec 9.1, `docs/mobile/bundle-v1.md`): a
 * `phantom://bundle/<base64url(gzip(json))>` deep link, or the same JSON bare (a `*.phantom`
 * file, or pasted text).
 */
object BundleCodec {
    fun decode(text: String): Result<Bundle> {
        val trimmed = text.trim()
        if (trimmed.isEmpty()) return Result.failure(IllegalArgumentException("empty input"))
        // Cap raw JSON and the still-encoded deep link before Base64 or the JSON parser allocates
        // another full-size copy. UTF-8 needs at least one byte per JVM char, so this is conservative.
        if (trimmed.length > MAX_BUNDLE_JSON_BYTES) {
            return Result.failure(IOException("bundle exceeds $MAX_BUNDLE_JSON_BYTES bytes"))
        }
        return try {
            val jsonText = if (trimmed.startsWith(DEEP_LINK_PREFIX, ignoreCase = true)) {
                val payload = trimmed.substring(DEEP_LINK_PREFIX.length)
                val gzipped = decodeBase64UrlBytes(payload)
                    ?: return Result.failure(IllegalArgumentException("deep link payload is not base64url"))
                gunzip(gzipped)
            } else {
                trimmed
            }
            val bundle = bundleJson.decodeFromString(Bundle.serializer(), jsonText)
            if (bundle.version > SUPPORTED_VERSION) {
                Result.failure(UnsupportedBundleVersionException("пакет новее приложения"))
            } else {
                Result.success(bundle)
            }
        } catch (e: SerializationException) {
            Result.failure(e)
        } catch (e: IllegalArgumentException) {
            Result.failure(e)
        } catch (e: IOException) {
            // GZIPInputStream reports malformed/truncated gzip with ZipException (an
            // IOException), not with either of the exception types above.
            Result.failure(e)
        }
    }

    /**
     * The same JSON [encode] gzips into the deep link, uncompressed — what LAN sync puts in an
     * HTTP body. A body has no length limit worth compressing for, and plain JSON is what the
     * desktop writes on the wire, so either side can read the other's without unwrapping a link.
     */
    fun encodeJson(b: Bundle): String = bundleJson.encodeToString(Bundle.serializer(), b)

    fun encode(b: Bundle): String {
        val jsonText = bundleJson.encodeToString(Bundle.serializer(), b)
        val gzipped = gzip(jsonText)
        val payload = Base64.getUrlEncoder().withoutPadding().encodeToString(gzipped)
        return DEEP_LINK_PREFIX + payload
    }

    private fun gzip(text: String): ByteArray {
        val out = ByteArrayOutputStream()
        GZIPOutputStream(out).use { it.write(text.toByteArray(Charsets.UTF_8)) }
        return out.toByteArray()
    }

    private fun gunzip(bytes: ByteArray): String =
        GZIPInputStream(bytes.inputStream()).use { input ->
            input.readBytesLimited(MAX_BUNDLE_JSON_BYTES).toString(Charsets.UTF_8)
        }
}

/**
 * Decodes url-safe base64 (RFC 4648 §5) into raw bytes, accepting the payload with or without
 * trailing `=` padding (the desktop writes without it — `docs/mobile/bundle-v1.md` 1). Returns
 * null rather than throwing on malformed input. Byte-level (not text): the payload here is
 * gzip data, which [app.phantom.config.parse]'s own base64 helper — decoding straight to a UTF-8
 * `String` — would corrupt.
 */
internal fun decodeBase64UrlBytes(s: String): ByteArray? {
    val core = s.trim().trimEnd('=')
    if (core.isEmpty()) return null
    val padded = core + "=".repeat((4 - core.length % 4) % 4)
    return try {
        Base64.getUrlDecoder().decode(padded)
    } catch (e: IllegalArgumentException) {
        null
    }
}

/**
 * Decodes standard or url-safe base64 into UTF-8 text, with or without `=` padding — the text
 * counterpart of [decodeBase64UrlBytes], used for `phantom://addsub/…` and similar deep links
 * whose payload is a plain string rather than gzip bytes.
 */
internal fun decodeBase64Text(s: String): String? {
    val core = s.trim().trimEnd('=').replace('-', '+').replace('_', '/')
    if (core.isEmpty()) return null
    val padded = core + "=".repeat((4 - core.length % 4) % 4)
    return try {
        String(Base64.getDecoder().decode(padded), Charsets.UTF_8)
    } catch (e: IllegalArgumentException) {
        null
    }
}
