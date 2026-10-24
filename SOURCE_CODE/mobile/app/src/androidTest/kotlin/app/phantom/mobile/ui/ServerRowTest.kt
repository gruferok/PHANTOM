package app.phantom.mobile.ui

import androidx.activity.ComponentActivity
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.data.entity.ServerEntity
import app.phantom.mobile.ui.servers.ServerRow
import app.phantom.mobile.ui.theme.PhantomTheme
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test

/** Regression test for the "pool profile names" failure mode (a name thousands of characters
 * long must not grow the row): [ServerRow] renders the name with `maxLines = 1` + `Ellipsis`,
 * never sized or laid out by the text itself — spec 10.1, global constraint on server names. */
class ServerRowTest {

    @get:Rule
    val composeTestRule = createAndroidComposeRule<ComponentActivity>()

    @Test fun longNameDoesNotGrowRowHeight() {
        val shortName = "vk.com"
        val longName = "s".repeat(4000)

        composeTestRule.setContent {
            PhantomTheme {
                Column {
                    // The tag sits on a Box wrapping the whole (clickable) row, not inside it:
                    // PhCard's clickable merges descendant semantics, so a tag placed on a
                    // descendant of a merged node isn't individually addressable — the same
                    // pattern ThemeGalleryTest uses for its own long-name regression check.
                    Box(modifier = Modifier.fillMaxWidth().testTag("row-short")) {
                        ServerRow(server = server(shortName), verdicts = emptyList(), onClick = {})
                    }
                    Box(modifier = Modifier.fillMaxWidth().testTag("row-long")) {
                        ServerRow(server = server(longName), verdicts = emptyList(), onClick = {})
                    }
                }
            }
        }
        composeTestRule.waitForIdle()

        val shortHeight = composeTestRule.onNodeWithTag("row-short").fetchSemanticsNode().size.height
        val longHeight = composeTestRule.onNodeWithTag("row-long").fetchSemanticsNode().size.height

        assertEquals(shortHeight, longHeight)
    }

    private fun server(name: String) = ServerEntity(
        subscriptionId = null,
        name = name,
        link = "vless://example",
        spec = ServerSpec(protocol = "vless", name = name, address = "example.com", port = 443, core = CoreKind.SINGBOX),
        identityKey = "k-$name".take(64),
    )
}
