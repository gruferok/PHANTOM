package app.phantom.sub.bundle

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class BundleCodecTest {
    private val fixture = javaClass.getResource("/bundle-v1.json")!!.readText()

    @Test fun rawJsonAccepted() {
        assertTrue(BundleCodec.decode(fixture).isSuccess)
    }

    @Test fun roundTripThroughDeepLink() {
        val b = BundleCodec.decode(fixture).getOrThrow()
        assertEquals(b, BundleCodec.decode(BundleCodec.encode(b)).getOrThrow())
    }

    @Test fun newerVersionRejected() {
        assertTrue(BundleCodec.decode(fixture.replace("\"version\": 1", "\"version\": 2")).isFailure)
    }

    @Test fun garbageInputFails() {
        assertTrue(BundleCodec.decode("not json, not a bundle link, not anything").isFailure)
    }

    @Test fun deepLinkPrefixIsCaseInsensitive() {
        val b = BundleCodec.decode(fixture).getOrThrow()
        val link = BundleCodec.encode(b)
        val upperPrefixed = link.replaceFirst("phantom://bundle/", "PHANTOM://BUNDLE/")
        assertEquals(b, BundleCodec.decode(upperPrefixed).getOrThrow())
    }

    @Test fun acceptsPaddedPayload() {
        // The desktop always writes without `=` padding (bundle-v1.md §1); a reader built by hand
        // may not.
        val b = BundleCodec.decode(fixture).getOrThrow()
        val link = BundleCodec.encode(b)
        val payload = link.removePrefix("phantom://bundle/")
        val padded = "phantom://bundle/" + payload + "=".repeat((4 - payload.length % 4) % 4)
        assertEquals(b, BundleCodec.decode(padded).getOrThrow())
    }

    @Test fun malformedGzipReturnsFailureInsteadOfThrowing() {
        val payload = java.util.Base64.getUrlEncoder().withoutPadding()
            .encodeToString("this is not gzip".toByteArray(Charsets.UTF_8))
        assertTrue(BundleCodec.decode("phantom://bundle/$payload").isFailure)
    }

    @Test fun gzipExpansionIsBounded() {
        val compressed = java.io.ByteArrayOutputStream()
        java.util.zip.GZIPOutputStream(compressed).use { output ->
            output.write(ByteArray(MAX_BUNDLE_JSON_BYTES + 1))
        }
        val payload = java.util.Base64.getUrlEncoder().withoutPadding().encodeToString(compressed.toByteArray())
        val result = BundleCodec.decode("phantom://bundle/$payload")
        assertTrue(result.isFailure)
        assertTrue(result.exceptionOrNull()?.message?.contains("exceeds") == true)
    }

    @Test fun rawJsonIsBoundedBeforeParsing() {
        val result = BundleCodec.decode("x".repeat(MAX_BUNDLE_JSON_BYTES + 1))
        assertTrue(result.isFailure)
        assertTrue(result.exceptionOrNull()?.message?.contains("exceeds") == true)
    }
}
