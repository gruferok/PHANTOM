package app.phantom.service.log

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class EventLogTest {
    @get:Rule val tmp = TemporaryFolder()

    @Test fun rotatesAtLimit() {
        val dir = tmp.newFolder("logs")
        val log = EventLog(dir, maxBytes = 100, files = 3)

        repeat(50) { i -> log.write("vpn", "event number $i with some padding text") }

        val logFiles = dir.listFiles { f -> f.name.startsWith("events.log") }!!
        assertEquals(3, logFiles.size)
        assertFalse(File(dir, "events.log.3").exists())
    }

    @Test fun everyLineRedacted() {
        val dir = tmp.newFolder("logs")
        val log = EventLog(dir, maxBytes = 1_048_576, files = 5)

        log.write("sub", "Cookie: SAPISID=secret; NID=1")

        val content = File(dir, "events.log").readText()
        assertFalse("secret" in content)
        assertTrue("Cookie" in content)
    }
}
