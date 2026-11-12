package app.phantom.checks

import org.junit.Assert.assertEquals
import org.junit.Test

class SapisidHashTest {
    @Test fun knownVector() {
        // sha1("1700000000 abc https://aistudio.google.com") in hex; one value carrying all three flavours, as the desktop sends it.
        val expected = java.security.MessageDigest.getInstance("SHA-1")
            .digest("1700000000 abc https://aistudio.google.com".toByteArray()).joinToString("") { "%02x".format(it) }
        val s = "1700000000_$expected"
        assertEquals("SAPISIDHASH $s SAPISID1PHASH $s SAPISID3PHASH $s", SapisidHash.header("abc", "https://aistudio.google.com", 1700000000))
    }

    @Test fun literalVector() {
        // sha1("1 a b"), computed outside the JVM with sha1sum.
        val s = "1_7b87503d0db4c9574dcb3bce7400991583e493b7"
        assertEquals("SAPISIDHASH $s SAPISID1PHASH $s SAPISID3PHASH $s", SapisidHash.header("a", "b", 1))
    }
}
