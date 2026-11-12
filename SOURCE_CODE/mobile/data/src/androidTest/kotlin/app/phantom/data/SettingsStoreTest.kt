package app.phantom.data

import android.content.Context
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import app.phantom.data.model.ManualWatchdogConfig
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

/**
 * DataStore Preferences reads/writes real files, so there's no JVM-unit-test pattern for it yet
 * in this module (no Robolectric dependency) — covered here instead, on the emulator. Every
 * assertion checks a value this test just wrote, so runs don't depend on (or fight over) whatever
 * state a previous run left in the on-device preferences file.
 */
@RunWith(AndroidJUnit4::class)
class SettingsStoreTest {
    private val store = SettingsStore(ApplicationProvider.getApplicationContext<Context>())

    @Test
    fun testUrlRoundTrips() = runTest {
        store.setTestUrl("https://example.com/")
        assertEquals("https://example.com/", store.testUrl.first())
    }

    @Test
    fun remoteDnsRoundTrips() = runTest {
        store.setRemoteDns("https://1.1.1.1/dns-query")
        assertEquals("https://1.1.1.1/dns-query", store.remoteDns.first())
    }

    @Test
    fun mtuAcceptsInRangeValue() = runTest {
        assertTrue(store.setMtu(1400))
        assertEquals(1400, store.mtu.first())
    }

    @Test
    fun mtuRejectsOutOfRangeValue() = runTest {
        store.setMtu(1400)

        assertFalse(store.setMtu(575))
        assertFalse(store.setMtu(9001))

        assertEquals(1400, store.mtu.first())
    }

    @Test
    fun ipv6RoundTrips() = runTest {
        store.setIpv6(true)
        assertEquals(true, store.ipv6.first())
    }

    @Test
    fun manualWatchdogRoundTrips() = runTest {
        val config = ManualWatchdogConfig(enabled = true, intervalMin = 30, checkId = 7)

        store.setManualWatchdog(config)

        assertEquals(config, store.manualWatchdog.first())
    }
}
