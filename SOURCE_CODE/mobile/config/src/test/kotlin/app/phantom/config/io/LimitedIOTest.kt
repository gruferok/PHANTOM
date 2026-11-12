package app.phantom.config.io

import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.IOException
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test

class LimitedIOTest {
    @Test fun acceptsInputExactlyAtLimit() {
        val bytes = ByteArray(8_192) { it.toByte() }
        assertArrayEquals(bytes, ByteArrayInputStream(bytes).readBytesLimited(bytes.size))
    }

    @Test fun rejectsInputOneByteOverLimitWithoutReadingToEof() {
        val error = assertThrows(IOException::class.java) {
            ByteArrayInputStream(ByteArray(65)).readBytesLimited(64)
        }
        assertEquals("input exceeds 64 bytes", error.message)
    }

    @Test fun streamingCopyEnforcesSameLimit() {
        val output = ByteArrayOutputStream()
        assertThrows(IOException::class.java) {
            ByteArrayInputStream(ByteArray(9)).copyToLimited(output, 8)
        }
    }
}
