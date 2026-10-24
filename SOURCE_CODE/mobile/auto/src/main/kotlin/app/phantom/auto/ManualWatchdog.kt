package app.phantom.auto

import app.phantom.checks.CheckRunner
import app.phantom.checks.CheckTarget
import app.phantom.coreapi.CoreApi
import app.phantom.coreapi.Verdict

/**
 * Watchdog of a hand-picked server (spec 6.4): the caller ticks it every N minutes with the check
 * from the settings; a failed check is reported through [notify] — once per run of failures — and
 * nothing is ever switched. The text passed to [notify] is `«<check>»: <verdict>`; the service puts
 * it into its (Russian) notification and redacts it before logging.
 */
class ManualWatchdog(
    @Suppress("unused") private val core: CoreApi, // the runner holds the same core; kept for the plan's signature
    private val runner: CheckRunner,
    private val notify: (String) -> Unit,
) {
    private var failing = false

    suspend fun tick(server: Candidate, check: NamedCheck) {
        val outcome = runner.run(check.spec, check.sapisid, check.origin, CheckTarget(server.key, server.probe))
        if (outcome.verdict == Verdict.OK) {
            failing = false
            return
        }
        if (failing) return
        failing = true
        val error = outcome.error?.let { " ($it)" }.orEmpty()
        notify("«${check.spec.name}»: ${outcome.verdict.wire}$error")
    }
}
