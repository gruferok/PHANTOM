package app.phantom.mobile

import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import app.phantom.service.log.CoreLogBuffer
import app.phantom.service.log.LogExporter
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

/**
 * Regression test for the two things the previous lane's report flagged as unverified handoffs
 * (task 20 non-UI report, "LogExporter returns file:// Uri; FileProvider + content:// is carried
 * into the UI lane"): the `:app` manifest's `<provider>` + `file_paths.xml` must actually resolve
 * at runtime, not just satisfy the manifest merger at compile time.
 */
@RunWith(AndroidJUnit4::class)
class LogExporterFileProviderTest {

    @Test fun zipReturnsAContentUriTheProviderCanOpen() {
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val coreLog = CoreLogBuffer().apply { append("sing-box started") }

        val uri = LogExporter.zip(context, coreLog)

        assertEquals("content", uri.scheme)
        assertEquals("${context.packageName}.fileprovider", uri.authority)
        context.contentResolver.openInputStream(uri).use { stream ->
            assertTrue("FileProvider must actually serve the zip's bytes", (stream?.available() ?: 0) > 0)
        }
    }
}
