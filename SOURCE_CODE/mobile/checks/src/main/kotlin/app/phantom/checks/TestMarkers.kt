package app.phantom.checks

/**
 * Per-address test markers (the mobile counterpart of the desktop's
 * `ProfileTestMarker` / `TestMarkerIDs`). Testing never deletes or moves an address: every stage
 * writes one marker per address, and the lists are sorted by those markers instead.
 *
 * A missing marker means "not measured", which is deliberately different from a failed marker —
 * a server nobody asked about must not look like a server that failed.
 */
object MarkerStages {
    /** A direct probe of the address itself. */
    const val DIRECT_PING = "direct_ping"

    /** A probe of the address through the group's reference server. */
    const val CHAIN_PING = "chain_ping"

    /** Latency ceiling of a plan. */
    const val MAX_LATENCY = "max_latency"

    /** Throughput of the address measured directly. */
    const val SPEED = "speed"

    /** Throughput floor of a plan. */
    const val MIN_SPEED = "min_speed"

    /** Throughput of the address reached through the reference server. */
    const val REFERENCE_SPEED = "reference_speed"

    /** The reference server itself: it answered a probe. */
    const val REFERENCE_PREFLIGHT = "reference_preflight"

    /** Prefix of a per-check marker: `service_check:<checkId>`, so a list can say which checks an
     * address passes instead of collapsing them into one verdict. */
    const val SERVICE_CHECK_PREFIX = "service_check:"

    fun serviceCheck(checkId: Long): String = SERVICE_CHECK_PREFIX + checkId

    fun isServiceCheck(stageId: String): Boolean = stageId.startsWith(SERVICE_CHECK_PREFIX)

    fun checkIdOf(stageId: String): Long? =
        if (!isServiceCheck(stageId)) null else stageId.removePrefix(SERVICE_CHECK_PREFIX).toLongOrNull()

    /** Names the fixed stages; a per-check marker is named by its check, so pass [checkNames]. */
    fun displayName(stageId: String, checkNames: Map<Long, String> = emptyMap()): String = when {
        stageId == DIRECT_PING -> "Прямой пинг"
        stageId == CHAIN_PING -> "Через эталон"
        stageId == MAX_LATENCY -> "Порог пинга"
        stageId == SPEED -> "Скорость (напрямую)"
        stageId == MIN_SPEED -> "Порог скорости"
        stageId == REFERENCE_SPEED -> "Скорость через эталон"
        stageId == REFERENCE_PREFLIGHT -> "Проверка эталона"
        isServiceCheck(stageId) -> checkIdOf(stageId)?.let { id ->
            checkNames[id]?.let { "Проверка · $it" } ?: "Проверка #$id"
        } ?: stageId
        else -> stageId
    }

    /** The sorts the app offers for the fixed stages, before the per-check ones are appended. */
    val fixedOrder: List<String> =
        listOf(DIRECT_PING, CHAIN_PING, REFERENCE_PREFLIGHT, SPEED, REFERENCE_SPEED, MAX_LATENCY, MIN_SPEED)
}

/** One stage's verdict for one address. Metrics keep -1 for "not measured by this stage". */
data class ServerMarker(
    val stageId: String,
    val passed: Boolean,
    val measuredAt: Long,
    val reason: String = "",
    val latencyMs: Long = -1,
    val dlBps: Long = -1,
    val ulBps: Long = -1,
) {
    /** The rate a speed sort uses: download when there is one, upload otherwise. */
    val speedBps: Long get() = if (dlBps > 0) dlBps else ulBps
}

/**
 * How the servers list is ordered. [Marker] is the dynamic, per-stage sort: the same list can be
 * re-ordered by "through the reference" or by "reference speed" without re-running anything.
 */
sealed interface ServerSort {
    data object Manual : ServerSort
    data object Latency : ServerSort
    data object Speed : ServerSort
    data object Name : ServerSort
    /** По числу неудач подряд: сначала рабочие (0), затем по возрастанию — ЧС в конце. */
    data object FailCount : ServerSort
    /** По времени последней проверки: сначала недавно проверяемые. */
    data object LastCheckAt : ServerSort
    data class Marker(val stageId: String, val reversed: Boolean = false) : ServerSort
}

/** What the sorter needs to know about one row; the app maps [app.phantom.data.entity.ServerEntity]
 * down to this, which keeps this file free of Room and of the Android SDK. */
data class SortableServer(
    val id: Long,
    val name: String,
    val latencyMs: Long,
    val speedBps: Long,
    val markers: Map<String, ServerMarker>,
    /** Число неудач подряд (из server_check_stats). Для сортировки FailCount. */
    val failCount: Long = 0,
    /** Время последней проверки, epoch ms. Для сортировки LastCheckAt. */
    val lastCheckAt: Long = 0,
)

object ServerSorting {
    /**
     * Three-way comparison used by [sort]. `null` means the address has no marker for that stage:
     * unmarked rows go last in both directions, exactly as on the desktop — a row nobody measured
     * is not a row that failed, and it must not jump to the top when the order is reversed.
     *
     * Ordinary order per stage: passed first, then the lower latency, then the higher rate.
     * [reversed] flips the verdict and the latency order; for [MarkerStages.REFERENCE_SPEED] the
     * ordinary order is simply the fastest chain first, because that sort is a speed ranking and
     * not a pass/fail grouping (a measured rate below a floor still has a useful number).
     */
    fun compareMarkers(a: ServerMarker?, b: ServerMarker?, stageId: String, reversed: Boolean = false): Int {
        if ((a == null) != (b == null)) return if (a != null) -1 else 1
        if (a == null) return 0

        if (stageId == MarkerStages.REFERENCE_SPEED) {
            val speedA = a.speedBps
            val speedB = b.speedBps
            // An unmeasured rate never wins by being "reversed".
            if ((speedA > 0) != (speedB > 0)) return if (speedA > 0) -1 else 1
            return higherFirst(speedA, speedB, reversed)
        }

        if (a.passed != b.passed) {
            val aFirst = if (reversed) !a.passed else a.passed
            return if (aFirst) -1 else 1
        }
        if ((a.latencyMs >= 0) != (b.latencyMs >= 0)) return if (a.latencyMs >= 0) -1 else 1
        if (a.latencyMs >= 0 && a.latencyMs != b.latencyMs) {
            // Latency is the one metric whose ordinary direction is ascending.
            val lowerFirst = if (reversed) a.latencyMs > b.latencyMs else a.latencyMs < b.latencyMs
            return if (lowerFirst) -1 else 1
        }
        val speedA = a.speedBps
        val speedB = b.speedBps
        if ((speedA > 0) != (speedB > 0)) return if (speedA > 0) -1 else 1
        return higherFirst(speedA, speedB, reversed)
    }

    /** Higher first by default; the flag flips the order rather than the meaning of the metric. */
    private fun higherFirst(a: Long, b: Long, reversed: Boolean): Int {
        if (a == b) return 0
        val aFirst = if (reversed) a < b else a > b
        return if (aFirst) -1 else 1
    }

    /** The list as the user selected it, stable within equal keys. */
    fun sort(servers: List<SortableServer>, sort: ServerSort): List<SortableServer> = when (sort) {
        ServerSort.Manual -> servers
        ServerSort.Name -> servers.sortedWith(compareBy(String.CASE_INSENSITIVE_ORDER) { it.name })
        ServerSort.Latency -> servers.sortedWith(latencyComparator())
        ServerSort.Speed -> servers.sortedWith(
            compareByDescending<SortableServer> { it.speedBps > 0 }.thenByDescending { it.speedBps },
        )
        /** failCount ASC: рабочие серверы (0 неудач) сверху, ЧС в конце. */
        ServerSort.FailCount -> servers.sortedWith(
            compareByDescending<SortableServer> { it.failCount == 0L }.thenBy { it.failCount },
        )
        /** lastCheckAt DESC: сначала недавно проверяемые, никогда не проверяемые — в конце. */
        ServerSort.LastCheckAt -> servers.sortedWith(
            compareByDescending<SortableServer> { it.lastCheckAt > 0L }.thenByDescending { it.lastCheckAt },
        )
        is ServerSort.Marker -> servers.sortedWith { a, b ->
            compareMarkers(a.markers[sort.stageId], b.markers[sort.stageId], sort.stageId, sort.reversed)
        }
    }

    private const val PREFIX_MARKER = "marker:"

    /** The persisted form of a sort: stable and readable in the settings file. */
    fun spell(sort: ServerSort): String = when (sort) {
        ServerSort.Manual -> ""
        ServerSort.Latency -> "latency"
        ServerSort.Speed -> "speed"
        ServerSort.Name -> "name"
        ServerSort.FailCount -> "failcount"
        ServerSort.LastCheckAt -> "lastcheckat"
        is ServerSort.Marker -> PREFIX_MARKER + sort.stageId + if (sort.reversed) ":reversed" else ""
    }

    /** Anything unrecognised is the manual order — a settings value written by a newer build must
     * not leave the list unsortable. */
    fun parse(value: String): ServerSort = when {
        value.isEmpty() -> ServerSort.Manual
        value == "latency" -> ServerSort.Latency
        value == "speed" -> ServerSort.Speed
        value == "name" -> ServerSort.Name
        value == "failcount" -> ServerSort.FailCount
        value == "lastcheckat" -> ServerSort.LastCheckAt
        value.startsWith(PREFIX_MARKER) -> {
            val rest = value.removePrefix(PREFIX_MARKER)
            val reversed = rest.endsWith(":reversed")
            val stageId = if (reversed) rest.removeSuffix(":reversed") else rest
            if (stageId.isEmpty()) ServerSort.Manual else ServerSort.Marker(stageId, reversed)
        }
        else -> ServerSort.Manual
    }

    /** Answered servers first, by latency; a failed probe (-1) sinks to the bottom. */
    private fun latencyComparator(): Comparator<SortableServer> = Comparator { a, b ->
        val aOk = a.latencyMs > 0
        val bOk = b.latencyMs > 0
        when {
            aOk && bOk -> if (a.latencyMs == b.latencyMs) 0 else a.latencyMs.compareTo(b.latencyMs)
            aOk != bOk -> if (aOk) -1 else 1
            // Both unanswered: the one that was measured more recently is more useful, but this
            // file has no clock; keep the incoming order.
            else -> 0
        }
    }
}

/** Which stages an address passes, for the row's badges and the "passes everything" filter. */
object MarkerSummary {
    /** True when every marker on the address passed and there is at least one. */
    fun passesAll(markers: Collection<ServerMarker>): Boolean =
        markers.isNotEmpty() && markers.all { it.passed }

    fun failed(markers: Collection<ServerMarker>): List<ServerMarker> = markers.filter { !it.passed }

    /** The stages in display order: the fixed ones first, then per-check markers by check id. */
    fun orderedStages(markers: Collection<ServerMarker>): List<String> =
        markers.map { it.stageId }.distinct().sortedWith(
            compareBy(
                { stage -> MarkerStages.fixedOrder.indexOf(stage).let { if (it < 0) Int.MAX_VALUE else it } },
                { stage -> MarkerStages.checkIdOf(stage) ?: Long.MAX_VALUE },
                { stage -> stage },
            ),
        )
}
