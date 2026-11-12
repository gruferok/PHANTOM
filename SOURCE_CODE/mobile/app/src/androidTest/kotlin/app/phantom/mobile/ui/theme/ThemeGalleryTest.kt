package app.phantom.mobile.ui.theme

import android.graphics.Bitmap
import android.os.Environment
import androidx.activity.ComponentActivity
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onRoot
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File
import java.io.FileOutputStream

@RunWith(AndroidJUnit4::class)
class ThemeGalleryTest {

    @get:Rule
    val composeTestRule = createAndroidComposeRule<ComponentActivity>()

    @Test
    fun galleryRendersWithoutExceptions() {
        composeTestRule.setContent { ThemeGallery() }
        composeTestRule.waitForIdle()
    }

    @Test
    fun longServerNameDoesNotGrowCardHeight() {
        composeTestRule.setContent { ThemeGallery() }
        composeTestRule.waitForIdle()

        val shortHeight = composeTestRule.onNodeWithTag("gallery-card-short").fetchSemanticsNode().size.height
        val longHeight = composeTestRule.onNodeWithTag("gallery-card-long").fetchSemanticsNode().size.height

        assertEquals(shortHeight, longHeight)
    }

    @Test
    fun capturesGalleryScreenshot() {
        composeTestRule.setContent { ThemeGallery() }
        composeTestRule.waitForIdle()

        val bitmap = composeTestRule.onRoot().captureToImage().asAndroidBitmap()
        val targetContext = InstrumentationRegistry.getInstrumentation().targetContext
        val outDir = targetContext.getExternalFilesDir(null) ?: Environment.getExternalStorageDirectory()
        val outFile = File(outDir, "gallery.png")
        FileOutputStream(outFile).use { stream ->
            bitmap.compress(Bitmap.CompressFormat.PNG, 100, stream)
        }
    }
}
