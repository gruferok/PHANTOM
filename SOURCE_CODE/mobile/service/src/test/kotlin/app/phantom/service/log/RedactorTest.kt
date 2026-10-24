package app.phantom.service.log

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class RedactorTest {
    @Test fun cookieHidden() = assertFalse("SAPISID=secret" in Redactor.redact("Cookie: SAPISID=secret; NID=1"))
    @Test fun authorizationHidden() = assertFalse("abc" in Redactor.redact("Authorization: SAPISIDHASH 1_abc"))
    @Test fun subscriptionQueryHidden() = assertEquals("GET https://sub.example.com/api/sub?***", Redactor.redact("GET https://sub.example.com/api/sub?token=deadbeef"))
    @Test fun uuidInLinkHidden() = assertFalse("3a0429cc" in Redactor.redact("vless://3a0429cc-2586-46e4-85d3-a3d9e6dc0afa@h:443"))
    @Test fun plainLineUntouched() = assertEquals("sing-box started", Redactor.redact("sing-box started"))

    @Test fun jsonQuotedAuthorizationHidden() {
        val redacted = Redactor.redact("""request headers: {"Authorization": "SAPISIDHASH 1_abc", "X-Origin": "https://x"}""")
        assertFalse("SAPISIDHASH 1_abc" in redacted)
        assertTrue("\"Authorization\"" in redacted)
    }

    @Test fun jsonQuotedCookieHidden() {
        val redacted = Redactor.redact("""{"Cookie": "SAPISID=secret; NID=1"}""")
        assertFalse("secret" in redacted)
    }

    @Test fun jsonQuotedAuthSapisidHidden() {
        val redacted = Redactor.redact("""{"authSapisid":"topsecretcookie"}""")
        assertFalse("topsecretcookie" in redacted)
    }
}
