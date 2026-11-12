package app.phantom.auto

import app.phantom.checks.CheckRunner
import app.phantom.coreapi.CheckSpec
import app.phantom.coreapi.FakeCoreApi
import app.phantom.coreapi.ProbeOutbound
import app.phantom.coreapi.Verdict
import kotlinx.coroutines.test.runTest
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class ManualWatchdogTest {
    private val fake = FakeCoreApi()
    private val server = Candidate(1, "k1", "S1", ProbeOutbound(buildJsonObject { put("server", "k1") }), null)
    private val studio = NamedCheck(1, CheckSpec("Studio", "https://x"), "", "")

    @Test fun manualWatchdogNotifiesNeverSwitches() = runTest {
        val notes = mutableListOf<String>()
        val dog = ManualWatchdog(fake, CheckRunner(fake) { 0 }) { notes += it }
        fake.checks["k1" to "Studio"] = Verdict.REGION_BLOCKED
        dog.tick(server, studio)
        assertEquals(1, notes.size)
        assertTrue(notes.single(), notes.single().contains("Studio") && notes.single().contains("region_blocked"))
        assertTrue(fake.swaps.isEmpty())
    }

    @Test fun passingCheckIsSilentAndAFailureIsReportedOncePerStreak() = runTest {
        val notes = mutableListOf<String>()
        val dog = ManualWatchdog(fake, CheckRunner(fake) { 0 }) { notes += it }
        fake.checks["k1" to "Studio"] = Verdict.OK
        dog.tick(server, studio)
        assertTrue(notes.isEmpty())
        fake.checks["k1" to "Studio"] = Verdict.UNREACHABLE
        dog.tick(server, studio); dog.tick(server, studio)
        assertEquals(1, notes.size)
        fake.checks["k1" to "Studio"] = Verdict.OK
        dog.tick(server, studio)
        fake.checks["k1" to "Studio"] = Verdict.UNREACHABLE
        dog.tick(server, studio)
        assertEquals(2, notes.size)
    }
}
