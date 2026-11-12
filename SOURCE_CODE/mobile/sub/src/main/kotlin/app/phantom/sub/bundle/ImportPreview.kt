package app.phantom.sub.bundle

/**
 * What importing a [Bundle] will add or replace (spec 9.1): subscriptions match by URL, checks
 * and route profiles match by name — a match is listed as replaced, everything else as new.
 * [warnings] covers everything else worth telling the user before they commit: a rule referencing
 * a `server:<key>` this package doesn't carry, a server link that didn't parse, a check rule
 * [app.phantom.checks.KnownFalseRules] rewrote, a subscription URL or check name the package
 * carries twice (only the first is imported).
 */
data class ImportPreview(
    val newSubs: List<String>,
    val replacedSubs: List<String>,
    val newChecks: List<String>,
    val replacedChecks: List<String>,
    val newRoutes: List<String>,
    val replacedRoutes: List<String>,
    val warnings: List<String>,
)
