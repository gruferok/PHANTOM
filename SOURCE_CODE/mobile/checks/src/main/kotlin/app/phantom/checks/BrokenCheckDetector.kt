package app.phantom.checks

import app.phantom.coreapi.CheckOutcome
import app.phantom.coreapi.Verdict

/**
 * A check that stops deciding anything (typically an expired session cookie) answers `unknown`
 * everywhere. Spec 6.2: at least [MIN_ANSWERED] servers answered (UNREACHABLE is not an answer)
 * and at least [UNKNOWN_SHARE] of those answers are UNKNOWN → the check is broken.
 */
object BrokenCheckDetector {
    const val MIN_ANSWERED = 3
    const val UNKNOWN_SHARE = 0.8

    fun isBroken(outcomes: Collection<CheckOutcome>): Boolean {
        val answered = outcomes.filter { it.verdict != Verdict.UNREACHABLE }
        if (answered.size < MIN_ANSWERED) return false
        val unknown = answered.count { it.verdict == Verdict.UNKNOWN }
        return unknown.toDouble() / answered.size >= UNKNOWN_SHARE
    }
}
