package app.phantom.sub

import app.phantom.data.entity.FieldMode
import app.phantom.data.entity.IdentityEntity
import app.phantom.data.entity.IdentityField
import app.phantom.sub.identity.DeviceDefaults
import app.phantom.sub.identity.IdentityResolver
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class IdentityResolverTest {
    private val dev = DeviceDefaults("PHANTOM-Mobile/1.0", "0123456789abcdef", "Android", "Android 12", "Lenovo L71091")
    private fun id(vararg f: Pair<String, IdentityField>) = IdentityEntity(name = "t").let { e ->
        f.fold(e) { acc, (k, v) -> when (k) { "ua" -> acc.copy(userAgent = v); "hwid" -> acc.copy(hwid = v); "os" -> acc.copy(os = v); "ver" -> acc.copy(osVersion = v); else -> acc.copy(model = v) } } }

    @Test fun noIdentitySendsOnlyUserAgent() {
        val r = IdentityResolver.resolve(null, dev)
        assertEquals("PHANTOM-Mobile/1.0", r.userAgent); assertTrue(r.headers.isEmpty())
    }
    @Test fun customValuesGoToDeviceHeaders() {
        val r = IdentityResolver.resolve(id("ua" to IdentityField(FieldMode.CUSTOM, "v2raytun/android"),
            "hwid" to IdentityField(FieldMode.CUSTOM, "D7CBD842E3F357C5")), dev)
        assertEquals("v2raytun/android", r.userAgent)
        assertTrue("x-hwid" to "D7CBD842E3F357C5" in r.headers)
    }
    @Test fun omitSendsNothing() {
        val r = IdentityResolver.resolve(id("hwid" to IdentityField(FieldMode.OMIT), "ua" to IdentityField(FieldMode.OMIT)), dev)
        assertNull(r.userAgent); assertTrue(r.headers.none { it.first == "x-hwid" })
    }
    @Test fun inheritUsesDevice() = assertTrue("x-device-model" to "Lenovo L71091" in IdentityResolver.resolve(id(), dev).headers)
    @Test fun newlineValueIsDropped() {
        val r = IdentityResolver.resolve(id("hwid" to IdentityField(FieldMode.CUSTOM, "a\r\nX-Evil: 1")), dev)
        assertTrue(r.headers.none { it.first == "x-hwid" })
    }
    @Test fun tooLongValueIsDropped() =
        assertTrue(IdentityResolver.resolve(id("hwid" to IdentityField(FieldMode.CUSTOM, "a".repeat(1000))), dev).headers.none { it.first == "x-hwid" })
    @Test fun badHeaderNameIsDropped() {
        val e = IdentityEntity(name = "t", extraHeaders = listOf(listOf("X Bad", "1"), listOf("X-App-Version", "5.25.81")))
        val r = IdentityResolver.resolve(e, dev)
        assertEquals(listOf("X-App-Version" to "5.25.81"), r.headers.filter { it.first.startsWith("X-") })
    }
    @Test fun urlParamsAreAppendedNotReplaced() =
        assertEquals("https://a/sub?token=1&flag=x", IdentityResolver.applyUrlParams("https://a/sub?token=1", listOf("flag" to "x")))
    @Test fun cyrillicCustomValueIsDropped() {
        val r = IdentityResolver.resolve(id("hwid" to IdentityField(FieldMode.CUSTOM, "привет")), dev)
        assertTrue(r.headers.none { it.first == "x-hwid" })
    }
}
