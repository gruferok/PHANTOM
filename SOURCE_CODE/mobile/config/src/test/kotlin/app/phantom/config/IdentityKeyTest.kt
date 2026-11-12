package app.phantom.config

import app.phantom.config.parse.*
import org.junit.Assert.*
import org.junit.Test

class IdentityKeyTest {
    private val link = javaClass.getResource("/links/vless-reality-vision.txt")!!.readText().trim()
    private fun key(l: String) = IdentityKey.of((LinkParser.parse(l) as ParseResult.Ok).spec)
    @Test fun nameDoesNotChangeKey() = assertEquals(key(link.substringBefore('#') + "#A"), key(link.substringBefore('#') + "#B"))
    @Test fun fingerprintDoesNotChangeKey() = assertEquals(key(link.replace("fp=chrome", "fp=firefox")), key(link))
    @Test fun portChangesKey() = assertNotEquals(key(link), key(link.replace(":443", ":8443")))
    @Test fun keyIsSha256Hex() = assertTrue(key(link).matches(Regex("[0-9a-f]{64}")))
}
