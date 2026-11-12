package app.phantom.auto

import app.phantom.checks.CheckRunner
import app.phantom.coreapi.CheckSpec
import app.phantom.coreapi.FakeCoreApi
import app.phantom.coreapi.ProbeOutbound
import app.phantom.coreapi.SpeedResult
import app.phantom.coreapi.Verdict
import app.phantom.coreapi.auto.AutoModeConfig
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.async
import kotlinx.coroutines.launch
import kotlinx.coroutines.test.TestScope
import kotlinx.coroutines.test.UnconfinedTestDispatcher
import kotlinx.coroutines.test.advanceTimeBy
import kotlinx.coroutines.test.runTest
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

@OptIn(ExperimentalCoroutinesApi::class)
class AutoRuntimeTest {
    private val fake = FakeCoreApi()

    private class FakeSwitcher : Switcher {
        val calls = mutableListOf<String>()
        override suspend fun switchTo(serverId: Long, reason: String): Result<Unit> {
            calls += "switch:$serverId:$reason"; return Result.success(Unit)
        }
        override suspend fun startWith(serverId: Long): Result<Unit> {
            calls += "start:$serverId"; return Result.success(Unit)
        }
        val switches get() = calls.filter { it.startsWith("switch:") }
    }

    private fun cand(i: Long) = Candidate(i, "k$i", "S$i", ProbeOutbound(buildJsonObject { put("server", "k$i") }), null)
    private val studio = NamedCheck(1, CheckSpec("Studio", "https://x"), "", "")
    private fun mbps(m: Double) = SpeedResult((m * 1_000_000 / 8).toLong(), 0)
    private val plain = AutoModeConfig(name = "m", maxLatencyMs = 800, failuresToSwitch = 2, recheckMinutes = 10, reselectMinutes = 120)

    private inner class Rig(
        val scope: TestScope,
        var mode: AutoModeConfig = plain,
        var ids: List<Long> = listOf(1, 2, 3),
        var checks: List<NamedCheck> = emptyList(),
    ) {
        val switcher = FakeSwitcher()
        val events = mutableListOf<AutoEvent>()
        val records = mutableListOf<ProbeRecord>()
        val selector = Selector(fake, CheckRunner(fake) { scope.testScheduler.currentTime }, { scope.testScheduler.currentTime }, "http://cp.cloudflare.com/")
        val runtime = AutoRuntime(
            selector, switcher, { AutoInput(mode, ids.map(::cand), checks) }, scope.backgroundScope, { scope.testScheduler.currentTime },
            record = { records += it },
        )

        init {
            scope.backgroundScope.launch(UnconfinedTestDispatcher(scope.testScheduler)) { runtime.events.collect { events += it } }
        }
    }

    private fun latencies(vararg ms: Int) = ms.forEachIndexed { i, v -> fake.latency["k${i + 1}"] = v }

    @Test fun twoFailuresSwitchToFirstHealthyReserve() = runTest {
        latencies(100, 200, 300)
        val rig = Rig(this)
        assertTrue(rig.runtime.start().isSuccess)
        assertEquals(listOf("start:1"), rig.switcher.calls)
        fake.latency["k1"] = null
        rig.runtime.recheckNow(); rig.runtime.recheckNow()
        assertEquals(listOf("switch:2:recheck: unreachable ×2"), rig.switcher.switches)
        assertEquals(2L, rig.runtime.state.value.current)
        assertTrue(rig.events.contains(AutoEvent.Switched(1, 2, "recheck: unreachable ×2")))
    }

    @Test fun oneFailureDoesNotSwitch() = runTest {
        latencies(100, 200)
        val rig = Rig(this, ids = listOf(1, 2))
        rig.runtime.start()
        fake.latency["k1"] = null
        rig.runtime.recheckNow()
        assertTrue(rig.switcher.switches.isEmpty())
        // A pass in between resets the count.
        fake.latency["k1"] = 100; rig.runtime.recheckNow()
        fake.latency["k1"] = null; rig.runtime.recheckNow()
        assertTrue(rig.switcher.switches.isEmpty())
    }

    @Test fun reserveEntryFailingQuickCheckIsSkipped() = runTest {
        latencies(100, 200, 300)
        val rig = Rig(this)
        rig.runtime.start()
        assertEquals(listOf(2L, 3L), rig.runtime.state.value.reserve)
        fake.latency["k1"] = null; fake.latency["k2"] = null
        rig.runtime.recheckNow(); rig.runtime.recheckNow()
        assertEquals(listOf("switch:3:recheck: unreachable ×2"), rig.switcher.switches)
        assertEquals(RejectReason.Unreachable, rig.runtime.state.value.rejected[2L])
    }

    @Test fun emptyReserveTriggersFullSelect() = runTest {
        latencies(100)
        val rig = Rig(this, ids = listOf(1))
        rig.runtime.start()
        assertTrue(rig.runtime.state.value.reserve.isEmpty())
        // A new server shows up in the sources; the current one dies.
        rig.ids = listOf(1, 4); fake.latency["k4"] = 150; fake.latency["k1"] = null
        val pingsBefore = fake.urlCalls
        rig.runtime.recheckNow(); rig.runtime.recheckNow()
        assertTrue("select pinged everyone", fake.urlCalls - pingsBefore >= 4)
        assertEquals(listOf("switch:4:recheck: unreachable ×2"), rig.switcher.switches)
    }

    @Test fun unknownOnCurrentDoesNotSwitch() = runTest {
        latencies(100, 200)
        fake.checks["k1" to "Studio"] = Verdict.OK; fake.checks["k2" to "Studio"] = Verdict.OK
        val rig = Rig(this, mode = plain.copy(requiredCheckIds = listOf(1)), ids = listOf(1, 2), checks = listOf(studio))
        rig.runtime.start()
        fake.checks["k1" to "Studio"] = Verdict.UNKNOWN
        repeat(2) { rig.runtime.recheckNow() }
        assertTrue(rig.events.none { it is AutoEvent.CheckBroken })
        rig.runtime.recheckNow()
        assertEquals(1, rig.events.count { it == AutoEvent.CheckBroken("Studio") })
        repeat(2) { rig.runtime.recheckNow() }
        assertEquals(1, rig.events.count { it == AutoEvent.CheckBroken("Studio") })
        assertTrue(rig.switcher.switches.isEmpty())
        fake.checks["k1" to "Studio"] = Verdict.OK
        rig.runtime.recheckNow(); rig.runtime.recheckNow()
        assertEquals(1, rig.events.count { it == AutoEvent.CheckRecovered("Studio") })
    }

    @Test fun recheckIncludesSpeed() = runTest {
        latencies(100, 200)
        fake.speed["k1"] = mbps(20.0); fake.speed["k2"] = mbps(20.0)
        val rig = Rig(this, mode = plain.copy(minDlMbps = 5.0, failuresToSwitch = 1), ids = listOf(1, 2))
        rig.runtime.start()
        fake.speed["k1"] = mbps(1.0)
        rig.runtime.recheckNow()
        assertEquals(1, rig.switcher.switches.size)
        assertTrue(rig.switcher.switches.single(), rig.switcher.switches.single().startsWith("switch:2:recheck: speed"))
    }

    @Test fun reselectSwitchesOnlyIfBetterBy20Percent() = runTest {
        latencies(100, 300)
        val rig = Rig(this, ids = listOf(1, 2))
        rig.runtime.start()
        latencies(100, 85)
        rig.runtime.reselectNow("timer")
        assertTrue(rig.switcher.switches.isEmpty())
        assertTrue(rig.events.contains(AutoEvent.Reselected(2, false)))
        assertEquals(listOf(2L), rig.runtime.state.value.reserve)
        latencies(100, 70)
        rig.runtime.reselectNow("timer")
        assertEquals(listOf("switch:2:reselect: timer"), rig.switcher.switches)
        assertTrue(rig.events.contains(AutoEvent.Reselected(2, true)))
        assertEquals(listOf(1L), rig.runtime.state.value.reserve)
    }

    @Test fun timersRunOnlyWhileStarted() = runTest {
        latencies(100, 200)
        val rig = Rig(this, ids = listOf(1, 2))
        rig.runtime.start()
        val afterStart = fake.urlCalls
        advanceTimeBy(10 * 60_000L + 1)
        assertTrue("the recheck timer ran", fake.urlCalls > afterStart)
        rig.runtime.stop()
        val afterStop = fake.urlCalls
        advanceTimeBy(3_600_000L)
        assertEquals(afterStop, fake.urlCalls)
        assertEquals(false, rig.runtime.state.value.running)
    }

    @Test fun selectBrokenAtStartKeepsCurrentAndReports() = runTest {
        latencies(100, 100, 100, 100)
        for (i in 1..4) fake.checks["k$i" to "Studio"] = Verdict.OK
        val rig = Rig(this, mode = plain.copy(requiredCheckIds = listOf(1)), ids = listOf(1, 2, 3, 4), checks = listOf(studio))
        rig.runtime.start()
        for (i in 1..4) fake.checks["k$i" to "Studio"] = Verdict.UNKNOWN
        rig.runtime.reselectNow("timer")
        assertTrue(rig.switcher.switches.isEmpty())
        assertEquals(1L, rig.runtime.state.value.current)
        assertTrue(rig.events.contains(AutoEvent.CheckBroken("Studio")))
    }

    // --- carried rulings ---

    @Test fun deletedRequiredCheckRefusesToSelect() = runTest {
        latencies(100, 200)
        val rig = Rig(this, mode = plain.copy(requiredCheckIds = listOf(1, 99)), ids = listOf(1, 2), checks = listOf(studio))
        assertTrue(rig.runtime.start().isFailure)
        assertTrue(rig.switcher.calls.isEmpty())
        val none = rig.events.single() as AutoEvent.NoneQualified
        assertEquals(mapOf(1L to RejectReason.CheckDeleted(99), 2L to RejectReason.CheckDeleted(99)), none.rejected)
        assertEquals(0, fake.urlCalls)
    }

    @Test fun noneQualifiedAtStartReportsAndDoesNotStart() = runTest {
        val rig = Rig(this, ids = listOf(1, 2))
        assertTrue(rig.runtime.start().isFailure)
        assertTrue(rig.switcher.calls.isEmpty())
        assertEquals(AutoEvent.NoneQualified(mapOf(1L to RejectReason.Unreachable, 2L to RejectReason.Unreachable)), rig.events.single())
    }

    @Test fun unusableServersShowTheirReason() = runTest {
        latencies(100)
        val rig = Rig(this, ids = listOf(1))
        val runtime = AutoRuntime(
            rig.selector, rig.switcher,
            { AutoInput(plain, listOf(cand(1)), emptyList(), unusable = mapOf(7L to RejectReason.Unsupported("WireGuard"))) },
            backgroundScope, { testScheduler.currentTime },
        )
        runtime.start()
        assertEquals(RejectReason.Unsupported("WireGuard"), runtime.state.value.rejected[7L])
    }

    @Test fun freshExitFromRecheckIsRecorded() = runTest {
        latencies(100)
        fake.trace["k1"] = "ip=203.0.113.9\nloc=NL\n"
        val rig = Rig(this, mode = plain.copy(excludeExitCountries = listOf("RU")), ids = listOf(1))
        rig.runtime.start()
        rig.records.clear()
        advanceTimeBy(25 * 3_600_000L) // the timers recheck in between; the cache ages anyway
        rig.runtime.recheckNow()
        assertTrue(rig.records.any { it.serverId == 1L && it.exit?.country == "NL" && it.latencyMs == 100 })
    }

    @Test fun nextSwitchesToTheReserve() = runTest {
        latencies(100, 200)
        val rig = Rig(this, ids = listOf(1, 2))
        rig.runtime.start()
        rig.runtime.next("button")
        assertEquals(listOf("switch:2:next: button"), rig.switcher.switches)
        assertEquals(listOf(1L), rig.runtime.state.value.reserve)
    }

    // --- review fix round 1 ---

    @Test fun stopDuringSelectStartsNothing() = runTest {
        latencies(100, 200)
        val loaded = CompletableDeferred<Unit>()
        val release = CompletableDeferred<Unit>()
        val switcher = FakeSwitcher()
        val selector = Selector(fake, CheckRunner(fake) { testScheduler.currentTime }, { testScheduler.currentTime }, "http://cp.cloudflare.com/")
        val runtime = AutoRuntime(selector, switcher, {
            loaded.complete(Unit); release.await(); AutoInput(plain, listOf(cand(1), cand(2)), emptyList())
        }, backgroundScope, { testScheduler.currentTime })
        val started = async { runtime.start() }
        loaded.await()
        runtime.stop()
        release.complete(Unit)
        assertTrue(started.await().isFailure)
        assertTrue(switcher.calls.isEmpty())
        val pings = fake.urlCalls
        advanceTimeBy(3_600_000L)
        assertEquals(pings, fake.urlCalls)
    }

    @Test fun stoppedRuntimeNeverMovesTheVpn() = runTest {
        latencies(100, 200)
        val rig = Rig(this, ids = listOf(1, 2))
        rig.runtime.start()
        rig.runtime.stop()
        latencies(500, 10); fake.latency["k1"] = null
        rig.runtime.reselectNow("late"); rig.runtime.next("late"); rig.runtime.recheckNow(); rig.runtime.recheckNow()
        assertEquals(listOf("start:1"), rig.switcher.calls)
    }

    @Test fun failingLoadInATimerIsReportedNotThrown() = runTest {
        latencies(100, 200)
        var fail = false
        val errors = mutableListOf<Throwable>()
        val switcher = FakeSwitcher()
        val selector = Selector(fake, CheckRunner(fake) { testScheduler.currentTime }, { testScheduler.currentTime }, "http://cp.cloudflare.com/")
        val runtime = AutoRuntime(selector, switcher, {
            if (fail) error("авторежим 1 не найден")
            AutoInput(plain, listOf(cand(1), cand(2)), emptyList())
        }, backgroundScope, { testScheduler.currentTime }, errors = { errors += it })
        runtime.start()
        fail = true
        advanceTimeBy(3 * 3_600_000L)
        assertTrue(errors.isNotEmpty())
        assertEquals(listOf("start:1"), switcher.calls)
        assertTrue(runtime.state.value.running)
        runtime.stop()
    }

    @Test fun deadReserveEntryDoesNotEndTheVpn() = runTest {
        latencies(100, 200, 300)
        // Switching to k2 fails the way a failed restart does: the VPN is down afterwards.
        var up = true
        val calls = mutableListOf<String>()
        val switcher = object : Switcher {
            override suspend fun switchTo(serverId: Long, reason: String): Result<Unit> {
                calls += "switch:$serverId"
                if (serverId == 2L) { up = false; return Result.failure(IllegalStateException("restart failed")) }
                return Result.success(Unit)
            }
            override suspend fun startWith(serverId: Long): Result<Unit> { calls += "start:$serverId"; up = true; return Result.success(Unit) }
            override fun vpnUp() = up
        }
        val selector = Selector(fake, CheckRunner(fake) { testScheduler.currentTime }, { testScheduler.currentTime }, "http://cp.cloudflare.com/")
        val runtime = AutoRuntime(selector, switcher, { AutoInput(plain, (1L..3).map(::cand), emptyList()) }, backgroundScope, { testScheduler.currentTime })
        runtime.start()
        fake.latency["k1"] = null
        runtime.recheckNow(); runtime.recheckNow()
        assertEquals(listOf("start:1", "switch:2", "start:3"), calls)
        assertEquals(3L, runtime.state.value.current)
        assertEquals(false, runtime.busy.value)
        runtime.stop()
    }

    @Test fun brokenCheckReportedOncePerEpisodeAcrossReselects() = runTest {
        latencies(100, 100, 100, 100)
        for (i in 1..4) fake.checks["k$i" to "Studio"] = Verdict.OK
        val rig = Rig(this, mode = plain.copy(requiredCheckIds = listOf(1)), ids = listOf(1, 2, 3, 4), checks = listOf(studio))
        rig.runtime.start()
        for (i in 1..4) fake.checks["k$i" to "Studio"] = Verdict.UNKNOWN
        repeat(3) { rig.runtime.reselectNow("timer") }
        assertEquals(1, rig.events.count { it == AutoEvent.CheckBroken("Studio") })
        for (i in 1..4) fake.checks["k$i" to "Studio"] = Verdict.OK
        repeat(2) { rig.runtime.reselectNow("timer") }
        assertEquals(1, rig.events.count { it == AutoEvent.CheckRecovered("Studio") })
        rig.runtime.stop()
    }
}
