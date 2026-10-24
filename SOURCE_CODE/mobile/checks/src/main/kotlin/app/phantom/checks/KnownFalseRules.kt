package app.phantom.checks

import app.phantom.coreapi.CheckRuleSpec

/**
 * Rewrites check rules that are known to pass every server (spec 8, as the desktop's
 * ServiceChecksRepo repair): Google validates an API key before it looks at the region, so a
 * reply of `API_KEY_INVALID` says nothing about the region and must not be read as `ok`.
 */
object KnownFalseRules {
    private const val BODY_CONTAINS = "body_contains"
    private const val API_KEY_INVALID = "API_KEY_INVALID"

    fun repair(rules: List<CheckRuleSpec>): List<CheckRuleSpec> = rules.map { rule ->
        if (rule.match == BODY_CONTAINS && rule.value == API_KEY_INVALID && rule.verdict == "ok") {
            rule.copy(verdict = "unknown")
        } else {
            rule
        }
    }
}
