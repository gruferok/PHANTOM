package app.phantom.auto

import app.phantom.checks.CheckRunner
import app.phantom.coreapi.CheckSpec
import app.phantom.coreapi.FakeCoreApi
import app.phantom.coreapi.ProbeOutbound
import app.phantom.coreapi.SpeedResult
import app.phantom.coreapi.Verdict
import app.phantom.coreapi.auto.AutoModeConfig
import kotlinx.coroutines.test.runTest
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class SelectorTest {
    private val fake = FakeCoreApi()
    private var now = 1_000_000L
    private val sel = Selector(fake, CheckRunner(fake) { now }, { now }, "http://cp.cloudflare.com/")
    private fun cand(i: Long) = Candidate(i, "k$i", "S$i", ProbeOutbound(buildJsonObject { put("server", "k$i") }), null)
    private val studio = NamedCheck(1, CheckSpec("Studio", "https://x"), "", "")
    private val mode = AutoModeConfig(name = "m", maxLatencyMs = 800, requiredCheckIds = listOf(1), excludeExitCountries = listOf("RU"), minDlMbps = 5.0, speedTopN = 2)
    private fun trace(k: String, loc: String) { fake.trace[k] = "ip=203.0.113.1\nloc=$loc\n" }
    private fun mbps(m: Double) = SpeedResult((m * 1_000_000 / 8).toLong(), 0)

    @Test fun picksLowestLatencyAmongQualified() = runTest {
        for (i in 1L..3) { fake.latency["k$i"] = (100 * i).toInt(); trace("k$i", "NL"); fake.checks["k$i" to "Studio"] = Verdict.OK; fake.speed["k$i"] = mbps(20.0) }
        val r = sel.select(mode, (1L..3).map(::cand), listOf(studio)) as SelectOutcome.Picked
        assertEquals(1L, r.winner.candidate.serverId); assertEquals(listOf(2L, 3L), r.reserve.map { it.candidate.serverId })
    }

    @Test fun ruExitRejected() = runTest {
        fake.latency["k1"] = 50; trace("k1", "RU"); fake.latency["k2"] = 90; trace("k2", "DE")
        fake.checks["k2" to "Studio"] = Verdict.OK; fake.speed["k2"] = mbps(10.0)
        val r = sel.select(mode, listOf(cand(1), cand(2)), listOf(studio)) as SelectOutcome.Picked
        assertEquals(2L, r.winner.candidate.serverId); assertEquals(RejectReason.ExitCountry("RU"), r.rejected[1L])
    }

    @Test fun unknownExitRejected() = runTest {
        fake.latency["k1"] = 50; fake.trace["k1"] = null
        val r = sel.select(mode, listOf(cand(1)), listOf(studio))
        assertEquals(RejectReason.ExitUnknown, (r as SelectOutcome.NoneQualified).rejected[1L])
    }

    @Test fun latencyCeiling() = runTest {
        fake.latency["k1"] = 1340
        val r = sel.select(mode, listOf(cand(1)), listOf(studio)) as SelectOutcome.NoneQualified
        assertEquals(RejectReason.Latency(1340, 800), r.rejected[1L])
    }

    @Test fun brokenCheckAbortsSelection() = runTest {
        for (i in 1L..5) { fake.latency["k$i"] = 100; trace("k$i", "NL"); fake.checks["k$i" to "Studio"] = Verdict.UNKNOWN }
        val r = sel.select(mode, (1L..5).map(::cand), listOf(studio))
        assertTrue(r is SelectOutcome.CheckBroken); assertEquals("Studio", (r as SelectOutcome.CheckBroken).checkName)
    }

    @Test fun unknownIsNeverAPass() = runTest {
        fake.latency["k1"] = 100; trace("k1", "NL"); fake.checks["k1" to "Studio"] = Verdict.UNKNOWN
        assertTrue(sel.select(mode, listOf(cand(1)), listOf(studio)) is SelectOutcome.NoneQualified)
    }

    @Test fun measuredZeroSpeedFails() = runTest {
        fake.latency["k1"] = 100; trace("k1", "NL"); fake.checks["k1" to "Studio"] = Verdict.OK; fake.speed["k1"] = SpeedResult(0, 0)
        assertTrue(sel.select(mode, listOf(cand(1)), listOf(studio)) is SelectOutcome.NoneQualified)
    }

    @Test fun speedOnlyForTopNThenNextBatch() = runTest {
        for (i in 1L..5) { fake.latency["k$i"] = (10 * i).toInt(); trace("k$i", "NL"); fake.checks["k$i" to "Studio"] = Verdict.OK }
        fake.speed["k1"] = mbps(1.0); fake.speed["k2"] = mbps(1.0); fake.speed["k3"] = mbps(9.0); fake.speed["k4"] = mbps(9.0)
        val r = sel.select(mode, (1L..5).map(::cand), listOf(studio)) as SelectOutcome.Picked
        assertEquals(3L, r.winner.candidate.serverId); assertEquals(4, fake.speedCalls)   // k1,k2 fail, k3,k4 are the second batch; k5 not measured
        assertTrue(r.reserve.last().speed == null)                                      // k5 in reserve, "speed not checked"
    }

    @Test fun cachedExitReusedWithin24h() = runTest {
        fake.latency["k1"] = 100; fake.checks["k1" to "Studio"] = Verdict.OK; fake.speed["k1"] = mbps(9.0)
        val c = cand(1).copy(cachedExit = CachedExit("NL", "1.2.3.4", now - 3_600_000))
        sel.select(mode, listOf(c), listOf(studio)); assertEquals(0, fake.traceCalls)
    }

    @Test fun nameExcludeFilters() = runTest {
        val m = mode.copy(nameExclude = "(?i)авто")
        val r = sel.select(m, listOf(cand(1).copy(name = "🇫🇲 Авто | Самый быстрый")), listOf(studio)) as SelectOutcome.NoneQualified
        assertTrue(r.rejected[1L] is RejectReason.Name)
    }

    @Test fun noFiltersMeansPingOnly() = runTest {
        fake.latency["k1"] = 300; fake.latency["k2"] = 200
        val m = AutoModeConfig(name = "plain")
        val r = sel.select(m, listOf(cand(1), cand(2)), emptyList()) as SelectOutcome.Picked
        assertEquals(2L, r.winner.candidate.serverId); assertEquals(0, fake.traceCalls + fake.checkCalls + fake.speedCalls)
    }

    @Test fun sortBySpeed() = runTest {
        fake.latency["k1"] = 100; fake.latency["k2"] = 200
        for (i in 1L..2) { trace("k$i", "NL"); fake.checks["k$i" to "Studio"] = Verdict.OK }
        fake.speed["k1"] = mbps(10.0); fake.speed["k2"] = mbps(50.0)
        val r = sel.select(mode.copy(sortBy = "speed"), listOf(cand(1), cand(2)), listOf(studio)) as SelectOutcome.Picked
        assertEquals(2L, r.winner.candidate.serverId); assertEquals(listOf(1L), r.reserve.map { it.candidate.serverId })
    }

    // --- beyond the brief ---

    @Test fun unreachableRejected() = runTest {
        fake.latency["k2"] = 100
        val r = sel.select(AutoModeConfig(name = "plain"), listOf(cand(1), cand(2)), emptyList()) as SelectOutcome.Picked
        assertEquals(RejectReason.Unreachable, r.rejected[1L]); assertEquals(2L, r.winner.candidate.serverId)
    }

    @Test fun regionBlockedRejectedWithVerdict() = runTest {
        fake.latency["k1"] = 100; trace("k1", "NL"); fake.checks["k1" to "Studio"] = Verdict.REGION_BLOCKED
        val r = sel.select(mode, listOf(cand(1)), listOf(studio)) as SelectOutcome.NoneQualified
        assertEquals(RejectReason.Check("Studio", Verdict.REGION_BLOCKED), r.rejected[1L])
    }

    @Test fun speedRejectionCarriesMeasurement() = runTest {
        fake.latency["k1"] = 100; trace("k1", "NL"); fake.checks["k1" to "Studio"] = Verdict.OK; fake.speed["k1"] = mbps(2.0)
        val r = sel.select(mode, listOf(cand(1)), listOf(studio)) as SelectOutcome.NoneQualified
        assertEquals(RejectReason.Speed(2.0, 5.0, 0.0, 0.0), r.rejected[1L])
    }

    @Test fun staleCachedExitReprobedAndReported() = runTest {
        fake.latency["k1"] = 100; trace("k1", "NL"); fake.checks["k1" to "Studio"] = Verdict.OK; fake.speed["k1"] = mbps(9.0)
        val c = cand(1).copy(cachedExit = CachedExit("RU", "1.2.3.4", now - 25 * 3_600_000L))
        val r = sel.select(mode, listOf(c), listOf(studio)) as SelectOutcome.Picked
        assertEquals(1, fake.traceCalls)
        assertEquals(CachedExit("NL", "203.0.113.1", now), r.newExits[1L]); assertEquals("NL", r.winner.exit?.country)
    }

    @Test fun nameIncludeFilters() = runTest {
        fake.latency["k1"] = 100; fake.latency["k2"] = 50
        val m = AutoModeConfig(name = "plain", nameInclude = "S1")
        val r = sel.select(m, listOf(cand(1), cand(2)), emptyList()) as SelectOutcome.Picked
        assertEquals(1L, r.winner.candidate.serverId); assertEquals(RejectReason.Name("S1"), r.rejected[2L])
    }

    @Test fun invalidNamePatternRejectsInsteadOfPassing() = runTest {
        fake.latency["k1"] = 100
        val r = sel.select(AutoModeConfig(name = "plain", nameExclude = "(unclosed"), listOf(cand(1)), emptyList())
        assertEquals(RejectReason.Name("(unclosed"), (r as SelectOutcome.NoneQualified).rejected[1L])
    }

    @Test fun checksRunOnlyOnSurvivors() = runTest {
        fake.latency["k1"] = 100; trace("k1", "RU"); fake.latency["k2"] = 100; trace("k2", "NL"); fake.checks["k2" to "Studio"] = Verdict.OK
        fake.speed["k2"] = mbps(9.0)
        sel.select(mode, listOf(cand(1), cand(2), cand(3)), listOf(studio))
        assertEquals(1, fake.checkCalls)
    }

    @Test fun quickCheckIsPingAndChecksOnly() = runTest {
        fake.latency["k1"] = 100; fake.checks["k1" to "Studio"] = Verdict.OK
        assertNull(sel.quickCheck(mode, cand(1), listOf(studio)))
        assertEquals(0, fake.traceCalls + fake.speedCalls)
        fake.checks["k1" to "Studio"] = Verdict.UNKNOWN
        assertEquals(RejectReason.Check("Studio", Verdict.UNKNOWN), sel.quickCheck(mode, cand(1), listOf(studio)))
        fake.latency["k1"] = 900
        assertEquals(RejectReason.Latency(900, 800), sel.quickCheck(mode, cand(1), listOf(studio)))
    }

    @Test fun fullRecheckCoversSpeedAndStaleCountry() = runTest {
        fake.latency["k1"] = 100; trace("k1", "RU"); fake.checks["k1" to "Studio"] = Verdict.OK; fake.speed["k1"] = mbps(9.0)
        val fresh = cand(1).copy(cachedExit = CachedExit("NL", "1.2.3.4", now - 3_600_000))
        assertNull(sel.fullRecheck(mode, fresh, listOf(studio)))
        assertEquals(0, fake.traceCalls); assertEquals(1, fake.speedCalls)
        val stale = fresh.copy(cachedExit = CachedExit("NL", "1.2.3.4", now - 25 * 3_600_000L))
        assertEquals(RejectReason.ExitCountry("RU"), sel.fullRecheck(mode, stale, listOf(studio)))
        fake.speed["k1"] = SpeedResult(0, 0)
        assertEquals(RejectReason.Speed(0.0, 5.0, 0.0, 0.0), sel.fullRecheck(mode, fresh, listOf(studio)))
    }

    @Test fun exitCountryParse() {
        assertEquals(CachedExit("DE", "198.51.100.7", 0), ExitCountry.parse("fl=1\nip=198.51.100.7\nts=1\nloc=DE\ntls=TLSv1.3\n"))
        assertNull(ExitCountry.parse("ip=198.51.100.7\n"))
        assertNull(ExitCountry.parse("<html>blocked</html>"))
        assertNull(ExitCountry.parse("ip=1.1.1.1\nloc=XX\n"))
    }
}
