package app.phantom.mobile.ui

import app.phantom.data.entity.FieldMode
import app.phantom.data.entity.IdentityEntity
import app.phantom.data.entity.IdentityField
import app.phantom.mobile.ui.identity.IdentityViewModel
import app.phantom.sub.identity.DeviceDefaults
import app.phantom.sub.identity.IdentityResolver
import org.junit.Assert.assertEquals
import org.junit.Test

class IdentityViewModelTest {

    @Test fun identityPreviewShowsExactHeaders() {
        val device = DeviceDefaults(
            userAgent = "PHANTOM-Mobile/1.0",
            hwid = "aabbccdd11223344",
            os = "Android",
            osVersion = "Android 14",
            model = "Google Pixel 8",
        )
        val identity = IdentityEntity(
            name = "test",
            userAgent = IdentityField(FieldMode.CUSTOM, "custom-ua/1.0"),
            hwid = IdentityField(FieldMode.INHERIT),
            os = IdentityField(FieldMode.OMIT),
            osVersion = IdentityField(FieldMode.INHERIT),
            model = IdentityField(FieldMode.CUSTOM, "Pixel Fold"),
            extraHeaders = listOf(listOf("X-Extra", "extra-value")),
            urlParams = listOf(listOf("token", "abc123")),
        )

        val resolved = IdentityResolver.resolve(identity, device)
        val expected = buildList {
            resolved.userAgent?.let { add("User-Agent: $it") }
            resolved.headers.forEach { (name, value) -> add("$name: $value") }
            resolved.urlParams.forEach { (name, value) -> add("?$name: $value") }
        }

        assertEquals(expected, IdentityViewModel.preview(identity, device))
        // Sanity: the preview isn't trivially empty and does carry the OMIT/CUSTOM/INHERIT choices through.
        assertEquals(
            listOf(
                "User-Agent: custom-ua/1.0",
                "x-hwid: aabbccdd11223344",
                "x-ver-os: Android 14",
                "x-device-model: Pixel Fold",
                "X-Extra: extra-value",
                "?token: abc123",
            ),
            IdentityViewModel.preview(identity, device),
        )
    }

    @Test fun allInheritFallsBackToDeviceDefaultsEverywhere() {
        val device = DeviceDefaults(userAgent = "PHANTOM-Mobile/1.0", hwid = "h", os = "Android", osVersion = "Android 14", model = "m")
        val identity = IdentityEntity(name = "default")
        assertEquals(
            listOf("User-Agent: PHANTOM-Mobile/1.0", "x-hwid: h", "x-device-os: Android", "x-ver-os: Android 14", "x-device-model: m"),
            IdentityViewModel.preview(identity, device),
        )
    }
}
