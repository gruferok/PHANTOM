package app.phantom.mobile.ui.common

import androidx.compose.runtime.Composable
import androidx.compose.ui.res.stringResource
import app.phantom.mobile.R
import app.phantom.mobile.ui.theme.BadgeTone

/**
 * Display labels for the wire-protocol strings [app.phantom.coreapi.CheckRuleSpec]/
 * [app.phantom.data.entity.ServiceCheckEntity] carry (`ok`, `body_contains`, `GET`, ...). The
 * wire value itself is data (stored, sent to the core, matched against) and must never change;
 * these functions only decide what the button/badge showing it says. Unknown/future wire values
 * fall back to the raw string rather than crashing, since the core can introduce a verdict this
 * app doesn't know about yet.
 */
@Composable
fun verdictLabel(wire: String): String = when (wire) {
    "ok" -> stringResource(R.string.verdict_ok)
    "region_blocked" -> stringResource(R.string.verdict_region_blocked)
    "unreachable" -> stringResource(R.string.verdict_unreachable)
    "unknown" -> stringResource(R.string.verdict_unknown)
    else -> wire
}

fun verdictTone(wire: String): BadgeTone = when (wire) {
    "ok" -> BadgeTone.OK
    "region_blocked" -> BadgeTone.BLOCKED
    "unreachable" -> BadgeTone.UNREACHABLE
    "unknown" -> BadgeTone.UNKNOWN
    else -> BadgeTone.NEUTRAL
}

@Composable
fun matchLabel(match: String): String = when (match) {
    "body_contains" -> stringResource(R.string.check_match_body_contains)
    "status_equals" -> stringResource(R.string.check_match_status_equals)
    "header_contains" -> stringResource(R.string.check_match_header_contains)
    else -> match
}

@Composable
fun methodLabel(method: String): String = when (method) {
    "GET" -> stringResource(R.string.check_method_get)
    "POST" -> stringResource(R.string.check_method_post)
    else -> method
}
