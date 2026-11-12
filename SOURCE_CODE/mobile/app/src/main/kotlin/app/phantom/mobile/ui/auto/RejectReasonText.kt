package app.phantom.mobile.ui.auto

import androidx.compose.runtime.Composable
import androidx.compose.ui.res.stringResource
import app.phantom.auto.RejectReason
import app.phantom.coreapi.Verdict
import app.phantom.mobile.R

/** Indirection over Android's resource system so [describeReject] runs in a plain JVM test (the
 * task 19 brief's "строки из strings.xml через фейковый ресолвер") — [stringResource] itself
 * needs a real `Context`/composition. [string] takes the *raw* template for [resId] (no
 * substitution done yet) and applies [args] itself — [rejectReasonText] is the real,
 * `Composable`-backed resolver; a test supplies literal copies of the RU templates instead. */
fun interface RejectStringResolver {
    fun string(resId: Int, args: List<Any>): String
}

private fun RejectStringResolver.string(resId: Int): String = string(resId, emptyList())

/**
 * Full Russian text for one [RejectReason] (spec 6.2, task 19 brief step 1's exact wording),
 * shown in the auto mode status screen's rejected-servers table. Pure — the brief's own test
 * exercises this directly against a fake [RejectStringResolver], no Android needed.
 */
fun describeReject(reason: RejectReason, resolver: RejectStringResolver): String = when (reason) {
    is RejectReason.Name -> resolver.string(R.string.reject_name)
    RejectReason.Unreachable -> resolver.string(R.string.reject_unreachable)
    is RejectReason.Latency -> resolver.string(R.string.reject_latency, listOf(reason.ms, reason.max))
    is RejectReason.ExitCountry -> resolver.string(R.string.reject_exit_country, listOf(reason.country))
    RejectReason.ExitUnknown -> resolver.string(R.string.reject_exit_unknown)
    is RejectReason.Check -> resolver.string(R.string.reject_check, listOf(reason.checkName, checkVerdictWord(reason.verdict, resolver)))
    is RejectReason.Speed -> describeSpeed(reason, resolver)
    is RejectReason.Unsupported -> resolver.string(R.string.reject_unsupported, listOf(reason.message))
    is RejectReason.CheckDeleted -> resolver.string(R.string.reject_check_deleted)
}

private fun checkVerdictWord(verdict: Verdict, resolver: RejectStringResolver): String = when (verdict) {
    Verdict.UNKNOWN -> resolver.string(R.string.reject_check_unknown_word)
    Verdict.REGION_BLOCKED -> resolver.string(R.string.reject_check_region_blocked_word)
    Verdict.UNREACHABLE -> resolver.string(R.string.reject_check_unreachable_word)
    Verdict.OK -> "" // a check that passed never rejects a candidate — unreachable in practice.
}

/** Only a filter that's actually set (`min > 0`) is shown — `Speed(2.1, 5.0, 0.0, 0.0)` (no
 * upload filter) reads "2.1 < 5 Мбит/с", not "2.1 < 5.0 / 0.0 < 0.0". A whole-number threshold
 * (`5.0`) is trimmed to "5" the way spec 6.2's own examples write it. */
private fun describeSpeed(reason: RejectReason.Speed, resolver: RejectStringResolver): String {
    val parts = mutableListOf<String>()
    if (reason.minDl > 0 && reason.dlMbps < reason.minDl) parts += resolver.string(R.string.reject_speed_compare, listOf(trimMbps(reason.dlMbps), trimMbps(reason.minDl)))
    if (reason.minUl > 0 && reason.ulMbps < reason.minUl) parts += resolver.string(R.string.reject_speed_compare, listOf(trimMbps(reason.ulMbps), trimMbps(reason.minUl)))
    if (parts.isEmpty()) parts += resolver.string(R.string.reject_speed_compare, listOf(trimMbps(reason.dlMbps), trimMbps(reason.minDl)))
    return parts.joinToString(", ")
}

private fun trimMbps(v: Double): String =
    if (v == v.toLong().toDouble()) v.toLong().toString() else "%.1f".format(java.util.Locale.ROOT, v)

/** The real resolver: pre-fetches every raw template through [stringResource] (Composable,
 * called unconditionally) so [describeReject] itself stays a plain function. */
@Composable
fun rejectReasonText(reason: RejectReason): String {
    val templates = mapOf(
        R.string.reject_name to stringResource(R.string.reject_name),
        R.string.reject_unreachable to stringResource(R.string.reject_unreachable),
        R.string.reject_latency to stringResource(R.string.reject_latency),
        R.string.reject_exit_country to stringResource(R.string.reject_exit_country),
        R.string.reject_exit_unknown to stringResource(R.string.reject_exit_unknown),
        R.string.reject_check to stringResource(R.string.reject_check),
        R.string.reject_check_unknown_word to stringResource(R.string.reject_check_unknown_word),
        R.string.reject_check_region_blocked_word to stringResource(R.string.reject_check_region_blocked_word),
        R.string.reject_check_unreachable_word to stringResource(R.string.reject_check_unreachable_word),
        R.string.reject_speed_compare to stringResource(R.string.reject_speed_compare),
        R.string.reject_unsupported to stringResource(R.string.reject_unsupported),
        R.string.reject_check_deleted to stringResource(R.string.reject_check_deleted),
    )
    val resolver = RejectStringResolver { id, args -> String.format(templates.getValue(id), *args.toTypedArray()) }
    return describeReject(reason, resolver)
}
