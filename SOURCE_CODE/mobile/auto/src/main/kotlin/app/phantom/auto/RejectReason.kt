package app.phantom.auto

import app.phantom.coreapi.Verdict

/** Why a candidate was dropped by an auto mode (spec 6.2); shown on the mode's screen. */
sealed interface RejectReason {
    /** The name did not match `nameInclude`, matched `nameExclude`, or the pattern itself is invalid. */
    data class Name(val pattern: String) : RejectReason
    object Unreachable : RejectReason
    data class Latency(val ms: Int, val max: Int) : RejectReason
    data class ExitCountry(val country: String) : RejectReason
    object ExitUnknown : RejectReason
    data class Check(val checkName: String, val verdict: Verdict) : RejectReason
    data class Speed(val dlMbps: Double, val minDl: Double, val ulMbps: Double, val minUl: Double) : RejectReason

    /** The core cannot run this server type (WireGuard in v1); [message] is the generator's. */
    data class Unsupported(val message: String) : RejectReason

    /** A required check of the mode no longer exists: the mode selects nothing rather than run with fewer checks. */
    data class CheckDeleted(val checkId: Long) : RejectReason
}

/** Short English text for the event log (the UI renders reasons itself). */
fun RejectReason.describe(): String = when (this) {
    is RejectReason.Name -> "name /$pattern/"
    RejectReason.Unreachable -> "unreachable"
    is RejectReason.Latency -> "ping $ms > $max"
    is RejectReason.ExitCountry -> "exit $country"
    RejectReason.ExitUnknown -> "exit unknown"
    is RejectReason.Check -> "check «$checkName»: ${verdict.wire}"
    is RejectReason.Speed -> "speed %.1f/%.1f Mbps below %.1f/%.1f".format(java.util.Locale.ROOT, dlMbps, ulMbps, minDl, minUl)
    is RejectReason.Unsupported -> "unsupported: $message"
    is RejectReason.CheckDeleted -> "check $checkId deleted"
}
