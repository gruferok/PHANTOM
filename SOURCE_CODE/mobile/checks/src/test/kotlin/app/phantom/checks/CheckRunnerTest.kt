package app.phantom.checks

import app.phantom.coreapi.CheckRuleSpec
import app.phantom.coreapi.CheckSpec
import app.phantom.coreapi.FakeCoreApi
import app.phantom.coreapi.ProbeOutbound
import app.phantom.coreapi.Verdict
import kotlinx.coroutines.test.runTest
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class CheckRunnerTest {
    private val fake = FakeCoreApi()
    private var nowMs = 100_000L
    private val runner = CheckRunner(fake) { nowMs }
    private val target = CheckTarget("k1", ProbeOutbound(buildJsonObject { put("server", "k1") }))
    private val check = CheckSpec("Studio", "https://x", headers = listOf(listOf("Cookie", "SAPISID=abc")))
    private val origin = "https://aistudio.google.com"

    private fun CheckSpec.header(name: String): String? =
        headers.firstOrNull { it.getOrNull(0).equals(name, ignoreCase = true) }?.getOrNull(1)

    @Test fun signatureIsFreshPerCall() = runTest {
        // The clock is in milliseconds (shared with the auto-mode selector); the signature carries seconds.
        nowMs = 100_000
        runner.run(check, "abc", origin, target)
        val first = fake.lastCheck!!.header("Authorization")
        nowMs = 200_000
        runner.run(check, "abc", origin, target)
        val second = fake.lastCheck!!.header("Authorization")
        assertEquals(SapisidHash.header("abc", origin, 100), first)
        assertEquals(SapisidHash.header("abc", origin, 200), second)
        assertNotEquals(first, second)
    }

    @Test fun noSapisidNoAuthHeader() = runTest {
        runner.run(check, "", origin, target)
        val sent = fake.lastCheck!!
        assertNull(sent.header("Authorization"))
        assertNull(sent.header("Origin"))
        assertNull(sent.header("X-Origin"))
        assertEquals("SAPISID=abc", sent.header("Cookie"))
    }

    @Test fun coreErrorIsUnreachableNotOk() = runTest {
        fake.checkErrors["k1" to "Studio"] = "dial tcp: timeout"
        val outcome = runner.run(check, "abc", origin, target)
        assertEquals(Verdict.UNREACHABLE, outcome.verdict)
        assertNotNull(outcome.error)
    }

    @Test fun coreVerdictPassedThrough() = runTest {
        fake.checks["k1" to "Studio"] = Verdict.REGION_BLOCKED
        assertEquals(Verdict.REGION_BLOCKED, runner.run(check, "", origin, target).verdict)
    }

    @Test fun resolveAddsAuthorizationOriginAndXOrigin() {
        val r = runner.resolveHeaders(check, "abc", origin)
        assertEquals(SapisidHash.header("abc", origin, 100), r.header("Authorization"))
        assertEquals(origin, r.header("Origin"))
        assertEquals(origin, r.header("X-Origin"))
    }

    @Test fun handWrittenAuthorizationWins() {
        val c = check.copy(headers = check.headers + listOf(listOf("authorization", "SAPISIDHASH pasted")))
        val r = runner.resolveHeaders(c, "abc", origin)
        assertEquals(1, r.headers.count { it[0].equals("Authorization", ignoreCase = true) })
        assertEquals("SAPISIDHASH pasted", r.header("Authorization"))
    }

    @Test fun blankOriginFallsBackToAiStudio() {
        val r = runner.resolveHeaders(check, "abc", "")
        assertEquals(SapisidHash.header("abc", origin, 100), r.header("Authorization"))
        assertEquals(origin, r.header("Origin"))
    }

    @Test fun headerValuesTrimmedAndLineBreaksDropped() {
        val c = check.copy(headers = listOf(listOf(" Cookie ", "SAPISID=abc\n"), listOf("X-Bad", "a\r\nb"), listOf("", "v")))
        val r = runner.resolveHeaders(c, "", origin)
        assertEquals(listOf(listOf("Cookie", "SAPISID=abc")), r.headers)
    }

    @Test fun knownFalseRuleRepairedBeforeRun() = runTest {
        val c = check.copy(rules = listOf(CheckRuleSpec("body_contains", "API_KEY_INVALID", verdict = "ok")))
        runner.run(c, "", origin, target)
        assertEquals("unknown", fake.lastCheck!!.rules.single().verdict)
    }

    @Test fun rulesOrderAndOtherFieldsUntouched() {
        val c = check.copy(method = "POST", body = "[]", timeoutMs = 5000, defaultVerdict = "unknown")
        val r = runner.resolveHeaders(c, "abc", origin)
        assertTrue(r.copy(headers = c.headers) == c)
    }
}
