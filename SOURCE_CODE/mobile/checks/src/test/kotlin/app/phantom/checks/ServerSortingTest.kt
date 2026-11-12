package app.phantom.checks

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * The marker sort is the whole point of "markers instead of deletion": an address nobody measured
 * must never be treated as a failure, and the reference-speed ranking must stay a ranking even
 * when the plan's floor rejected the row.
 */
class ServerSortingTest {

    private fun marker(
        stageId: String,
        passed: Boolean = true,
        latencyMs: Long = -1,
        dlBps: Long = -1,
        ulBps: Long = -1,
    ) = ServerMarker(stageId, passed, measuredAt = 1L, latencyMs = latencyMs, dlBps = dlBps, ulBps = ulBps)

    private fun server(id: Long, markers: Map<String, ServerMarker> = emptyMap(), latencyMs: Long = 0) =
        SortableServer(id = id, name = "S$id", latencyMs = latencyMs, speedBps = 0, markers = markers)

    @Test fun unmarkedRowsSortLastButNeverBecomeFailures() {
        val measured = server(1, mapOf(MarkerStages.DIRECT_PING to marker(MarkerStages.DIRECT_PING, passed = false)))
        val unmeasured = server(2)

        val sorted = ServerSorting.sort(listOf(unmeasured, measured), ServerSort.Marker(MarkerStages.DIRECT_PING))
        assertEquals(listOf(1L, 2L), sorted.map { it.id })
        // Reversing the order must not promote the unmeasured row above a measured one.
        val reversed = ServerSorting.sort(listOf(unmeasured, measured), ServerSort.Marker(MarkerStages.DIRECT_PING, reversed = true))
        assertEquals(listOf(1L, 2L), reversed.map { it.id })
    }

    @Test fun passedRowsComeFirstThenFasterOnes() {
        val passedSlow = server(1, mapOf(MarkerStages.DIRECT_PING to marker(MarkerStages.DIRECT_PING, latencyMs = 300)))
        val passedFast = server(2, mapOf(MarkerStages.DIRECT_PING to marker(MarkerStages.DIRECT_PING, latencyMs = 40)))
        val failed = server(3, mapOf(MarkerStages.DIRECT_PING to marker(MarkerStages.DIRECT_PING, passed = false, latencyMs = 20)))

        val sorted = ServerSorting.sort(listOf(passedSlow, failed, passedFast), ServerSort.Marker(MarkerStages.DIRECT_PING))
        assertEquals(listOf(2L, 1L, 3L), sorted.map { it.id })
    }

    @Test fun referenceSpeedIsARankingNotAPassFailGrouping() {
        val belowFloor = server(1, mapOf(MarkerStages.REFERENCE_SPEED to marker(MarkerStages.REFERENCE_SPEED, passed = false, dlBps = 90_000_000)))
        val aboveFloor = server(2, mapOf(MarkerStages.REFERENCE_SPEED to marker(MarkerStages.REFERENCE_SPEED, passed = true, dlBps = 5_000_000)))

        val sorted = ServerSorting.sort(listOf(aboveFloor, belowFloor), ServerSort.Marker(MarkerStages.REFERENCE_SPEED))
        // The faster chain is first even though the plan rejected it: this sort ranks throughput.
        assertEquals(listOf(1L, 2L), sorted.map { it.id })
    }

    @Test fun unmeasuredReferenceSpeedIsLastInBothDirections() {
        val measured = server(1, mapOf(MarkerStages.REFERENCE_SPEED to marker(MarkerStages.REFERENCE_SPEED, dlBps = 1_000_000)))
        val unmeasured = server(2, mapOf(MarkerStages.REFERENCE_SPEED to marker(MarkerStages.REFERENCE_SPEED, passed = false)))

        assertEquals(
            listOf(1L, 2L),
            ServerSorting.sort(listOf(unmeasured, measured), ServerSort.Marker(MarkerStages.REFERENCE_SPEED, reversed = true)).map { it.id },
        )
    }

    @Test fun persistedSortRoundTrips() {
        listOf(
            ServerSort.Manual,
            ServerSort.Latency,
            ServerSort.Speed,
            ServerSort.Name,
            ServerSort.Marker(MarkerStages.REFERENCE_SPEED),
            ServerSort.Marker(MarkerStages.DIRECT_PING, reversed = true),
            ServerSort.Marker(MarkerStages.serviceCheck(42)),
        ).forEach { sort ->
            assertEquals(sort, ServerSorting.parse(ServerSorting.spell(sort)))
        }
        assertEquals(ServerSort.Manual, ServerSorting.parse("written-by-a-newer-build"))
    }

    @Test fun serviceCheckMarkersAreNamedPerCheck() {
        val id = MarkerStages.serviceCheck(7)
        assertTrue(MarkerStages.isServiceCheck(id))
        assertEquals(7L, MarkerStages.checkIdOf(id))
        assertEquals("Проверка · AI Studio", MarkerStages.displayName(id, mapOf(7L to "AI Studio")))
        assertEquals("Проверка #7", MarkerStages.displayName(id))
    }

    @Test fun summaryCountsFailuresAndOrderedStagesPutFixedOnesFirst() {
        val markers = listOf(
            marker(MarkerStages.serviceCheck(3)),
            marker(MarkerStages.REFERENCE_SPEED, passed = false),
            marker(MarkerStages.DIRECT_PING),
        )
        assertEquals(listOf(MarkerStages.DIRECT_PING, MarkerStages.REFERENCE_SPEED, MarkerStages.serviceCheck(3)),
            MarkerSummary.orderedStages(markers))
        assertEquals(1, MarkerSummary.failed(markers).size)
        assertTrue(!MarkerSummary.passesAll(markers))
        assertTrue(MarkerSummary.passesAll(listOf(marker(MarkerStages.DIRECT_PING))))
    }
}
