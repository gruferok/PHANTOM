package app.phantom.service

/**
 * When [PhantomVpnService] may leave the foreground and stop; main thread only.
 *
 * A stop that completes while a start is still on its way must not take the service
 * down under it, and the stop uses the last start id seen, so that a start sent after
 * it keeps the service too (stopSelf(startId) semantics).
 */
internal class StopGate {
    /** In the foreground for a VPN that runs, starts or is attached. */
    var active = false
        private set

    var lastStartId = 0
        private set

    private var pendingStarts = 0

    fun command(startId: Int) {
        lastStartId = startId
    }

    fun foreground() {
        active = true
    }

    fun startBegan() {
        active = true
        pendingStarts++
    }

    fun startEnded() {
        pendingStarts--
    }

    /** Only the start asking is pending: no newer start will take over the VPN. */
    fun onlyOneStartPending(): Boolean = pendingStarts == 1

    fun mayFinish(): Boolean = active && pendingStarts == 0

    /** The start id to stop with, or null when the service stays. */
    fun finish(): Int? {
        if (!mayFinish()) return null
        active = false
        return lastStartId
    }

    /** For a command that needs nothing done: the start id to stop with when the service is idle. */
    fun idleStop(): Int? = if (!active && pendingStarts == 0) lastStartId else null
}
