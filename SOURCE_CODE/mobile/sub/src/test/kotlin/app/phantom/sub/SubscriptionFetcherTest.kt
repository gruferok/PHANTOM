package app.phantom.sub

import app.phantom.sub.fetch.FetchResult
import app.phantom.sub.fetch.SubscriptionFetcher
import app.phantom.sub.fetch.UserInfo
import app.phantom.sub.identity.ResolvedIdentity
import kotlinx.coroutines.test.runTest
import okhttp3.OkHttpClient
import okhttp3.mockwebserver.MockResponse
import okhttp3.mockwebserver.MockWebServer
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class SubscriptionFetcherTest {
    private lateinit var server: MockWebServer
    private lateinit var fetcher: SubscriptionFetcher

    @Before fun setUp() {
        server = MockWebServer()
        server.start()
        fetcher = SubscriptionFetcher(OkHttpClient())
    }

    @After fun tearDown() {
        server.shutdown()
    }

    @Test fun sendsIdentityHeadersAndParams() = runTest {
        server.enqueue(MockResponse().setBody("dmxlc3M6Ly8="))
        fetcher.fetch(server.url("/sub?t=1").toString(), ResolvedIdentity("UA", listOf("x-hwid" to "H"), listOf("p" to "v")))
        val req = server.takeRequest()
        assertEquals("UA", req.getHeader("User-Agent")); assertEquals("H", req.getHeader("x-hwid")); assertEquals("/sub?t=1&p=v", req.path)
    }
    @Test fun parsesUserInfo() = runTest {
        server.enqueue(MockResponse().setBody("x").addHeader("subscription-userinfo", "upload=1; download=2; total=10; expire=1790000000"))
        val ok = fetcher.fetch(server.url("/").toString(), ResolvedIdentity(null, emptyList(), emptyList())) as FetchResult.Ok
        assertEquals(UserInfo(1, 2, 10, 1790000000), ok.userInfo)
    }
    @Test fun http403IsError() = runTest {
        server.enqueue(MockResponse().setResponseCode(403))
        assertTrue(fetcher.fetch(server.url("/").toString(), ResolvedIdentity(null, emptyList(), emptyList())) is FetchResult.Error)
    }
    @Test fun htmlBodyIsAnErrorNotZeroServers() = runTest {
        server.enqueue(MockResponse().setBody("<!DOCTYPE html><html>login</html>"))
        assertTrue(fetcher.fetch(server.url("/").toString(), ResolvedIdentity(null, emptyList(), emptyList())) is FetchResult.Error)
    }
    @Test fun omittedUserAgentSendsNoDefault() = runTest {
        server.enqueue(MockResponse().setBody("x"))
        fetcher.fetch(server.url("/").toString(), ResolvedIdentity(null, emptyList(), emptyList()))
        val req = server.takeRequest()
        assertNull(req.getHeader("User-Agent"))
    }
    @Test fun malformedUrlIsError() = runTest {
        assertTrue(fetcher.fetch("not a url", ResolvedIdentity(null, emptyList(), emptyList())) is FetchResult.Error)
    }

    @Test fun oversizedBodyIsErrorEvenWithoutContentLength() = runTest {
        server.enqueue(MockResponse().setBody("123456789").removeHeader("Content-Length"))
        val limited = SubscriptionFetcher(OkHttpClient(), maxBodyBytes = 8)

        val result = limited.fetch(server.url("/").toString(), ResolvedIdentity(null, emptyList(), emptyList()))

        assertTrue(result is FetchResult.Error)
        assertTrue((result as FetchResult.Error).message.contains("exceeds"))
    }
}
