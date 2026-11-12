package app.phantom.mobile.ui.settings

import androidx.activity.ComponentActivity
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performTextInput
import app.phantom.mobile.ui.theme.PhantomTheme
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test

/**
 * Regression test for the CRITICAL review finding: remote DNS / MTU must not commit (and so must
 * not restart the VPN) on every keystroke. [ApplyableField] is the fix — this proves the commit
 * really only fires on "Применить", not from typing, which is what the settings screen wires
 * both fields through.
 */
class ApplyableFieldTest {

    @get:Rule
    val composeTestRule = createAndroidComposeRule<ComponentActivity>()

    @Test fun typingDoesNotApplyUntilButtonPressed() {
        var applied = mutableListOf<String>()

        composeTestRule.setContent {
            PhantomTheme {
                ApplyableField(label = "mtu", committed = "1500", onApply = { applied.add(it) }, digitsOnly = true)
            }
        }

        composeTestRule.onNodeWithText("1500").performTextInput("9")
        composeTestRule.waitForIdle()

        assertTrue("typing must not call onApply", applied.isEmpty())

        composeTestRule.onNodeWithText("Применить").performClick()
        composeTestRule.waitForIdle()

        // performTextInput inserts at the field's default cursor position (start), so this is
        // "91500" not "15009" — the point of the assertion is that *some* edit reached onApply
        // only after the click, not before.
        assertEquals(listOf("91500"), applied)
    }

    @Test fun invalidDraftDisablesApply() {
        val applied = mutableListOf<String>()

        composeTestRule.setContent {
            PhantomTheme {
                ApplyableField(
                    label = "dns",
                    committed = "https://8.8.8.8/dns-query",
                    onApply = { applied.add(it) },
                    isValid = SettingsViewModel::isValidRemoteDns,
                )
            }
        }

        composeTestRule.onNodeWithText("https://8.8.8.8/dns-query").performTextInput("garbage")
        composeTestRule.waitForIdle()
        // The button exists but is disabled; a click on a disabled button is a no-op.
        composeTestRule.onNodeWithText("Применить").performClick()
        composeTestRule.waitForIdle()

        assertTrue("an invalid draft must never reach onApply", applied.isEmpty())
    }
}
