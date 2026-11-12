package app.phantom.checks

import app.phantom.coreapi.CheckRuleSpec
import org.junit.Assert.assertEquals
import org.junit.Test

class KnownFalseRulesTest {
    @Test fun apiKeyInvalidOkBecomesUnknown() {
        val rules = listOf(CheckRuleSpec(match = "body_contains", value = "API_KEY_INVALID", verdict = "ok"))
        assertEquals(
            listOf(CheckRuleSpec(match = "body_contains", value = "API_KEY_INVALID", verdict = "unknown")),
            KnownFalseRules.repair(rules),
        )
    }

    @Test fun otherRulesAndOrderUnchanged() {
        val rules = listOf(
            CheckRuleSpec(match = "body_contains", value = "User location is not supported", verdict = "region_blocked"),
            CheckRuleSpec(match = "body_contains", value = "API_KEY_INVALID", verdict = "ok"),
            CheckRuleSpec(match = "body_contains", value = "API_KEY_INVALID", verdict = "region_blocked"),
            CheckRuleSpec(match = "status_equals", value = "API_KEY_INVALID", verdict = "ok"),
            CheckRuleSpec(match = "header_contains", value = "API_KEY_INVALID", header = "x", verdict = "ok"),
            CheckRuleSpec(match = "body_contains", value = "api_key_invalid", verdict = "ok"),
            CheckRuleSpec(match = "status_equals", value = "200", verdict = "ok"),
        )
        val expected = rules.toMutableList().also { it[1] = it[1].copy(verdict = "unknown") }
        assertEquals(expected, KnownFalseRules.repair(rules))
    }

    @Test fun emptyStaysEmpty() = assertEquals(emptyList<CheckRuleSpec>(), KnownFalseRules.repair(emptyList()))
}
