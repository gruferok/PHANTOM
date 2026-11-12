package app.phantom.sub.fetch

import app.phantom.config.io.readBytesLimited
import app.phantom.sub.identity.IdentityResolver
import app.phantom.sub.identity.ResolvedIdentity
import java.io.IOException
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import okhttp3.Interceptor
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.Response

sealed interface FetchResult {
    data class Ok(val body: String, val userInfo: UserInfo?) : FetchResult
    data class Error(val message: String) : FetchResult
}

/**
 * Fetches a subscription body (spec 5.2 step 1). Tries [direct] first; on a network error it
 * retries through [viaProxy] if the tunnel is up. A timeout, a non-2xx response, an HTML page or
 * an empty body all come back as [FetchResult.Error] rather than silently looking like "0
 * servers" — as does a malformed URL or a header OkHttp itself refuses to send (it only accepts
 * US-ASCII; [IdentityResolver] already filters that, this is defense in depth).
 */
class SubscriptionFetcher(
    direct: OkHttpClient,
    viaProxy: OkHttpClient? = null,
    private val maxBodyBytes: Int = 16 * 1024 * 1024,
) {
    private val direct = direct.newBuilder()
        .callTimeout(TIMEOUT_SECONDS, TimeUnit.SECONDS)
        .addNetworkInterceptor(OmitUserAgentInterceptor)
        .build()
    private val viaProxy = viaProxy?.newBuilder()
        ?.callTimeout(TIMEOUT_SECONDS, TimeUnit.SECONDS)
        ?.addNetworkInterceptor(OmitUserAgentInterceptor)
        ?.build()

    suspend fun fetch(url: String, identity: ResolvedIdentity): FetchResult = withContext(Dispatchers.IO) {
        val request = try {
            val finalUrl = IdentityResolver.applyUrlParams(url, identity.urlParams)
            buildRequest(finalUrl, identity)
        } catch (e: IllegalArgumentException) {
            return@withContext FetchResult.Error(e.message ?: "invalid request")
        }

        val response = try {
            direct.newCall(request).execute()
        } catch (e: IOException) {
            val proxy = viaProxy ?: return@withContext FetchResult.Error(e.message ?: "network error")
            try {
                proxy.newCall(request).execute()
            } catch (e2: IOException) {
                return@withContext FetchResult.Error(e2.message ?: "network error")
            }
        }

        response.use { resp ->
            if (!resp.isSuccessful) return@withContext FetchResult.Error("HTTP ${resp.code}")
            val responseBody = resp.body ?: return@withContext FetchResult.Error("empty body")
            if (responseBody.contentLength() > maxBodyBytes) {
                return@withContext FetchResult.Error("subscription exceeds $maxBodyBytes bytes")
            }
            val body = try {
                responseBody.byteStream().use { it.readBytesLimited(maxBodyBytes) }.toString(Charsets.UTF_8)
            } catch (e: IOException) {
                return@withContext FetchResult.Error(e.message ?: "could not read response")
            }
            if (body.isBlank()) return@withContext FetchResult.Error("empty body")
            if (looksLikeHtml(body)) return@withContext FetchResult.Error("subscription format isn't supported")
            val userInfo = resp.header("subscription-userinfo")?.let(::parseUserInfo)
            FetchResult.Ok(body, userInfo)
        }
    }

    private fun buildRequest(url: String, identity: ResolvedIdentity): Request {
        val builder = Request.Builder().url(url)
        if (identity.userAgent != null) {
            builder.header("User-Agent", identity.userAgent)
        } else {
            // OkHttp's BridgeInterceptor adds a default "okhttp/<version>" User-Agent whenever
            // the request doesn't carry one; tag the request so the network interceptor below
            // (which runs after BridgeInterceptor) can strip it back out.
            builder.tag(OmitUserAgentInterceptor::class.java, OmitUserAgentInterceptor)
        }
        // addHeader (not header) so a repeated name appends, matching the desktop — except
        // User-Agent, which stays a single header rather than a duplicate.
        for ((name, value) in identity.headers) {
            if (name.equals("User-Agent", ignoreCase = true)) builder.header(name, value) else builder.addHeader(name, value)
        }
        return builder.build()
    }

    private fun looksLikeHtml(body: String): Boolean {
        val head = body.trimStart().lowercase()
        return head.startsWith("<html") || head.startsWith("<!doctype")
    }

    private fun parseUserInfo(header: String): UserInfo {
        val fields = header.split(";")
            .mapNotNull { part ->
                val kv = part.trim().split("=", limit = 2)
                if (kv.size == 2) kv[0].trim() to (kv[1].trim().toLongOrNull() ?: 0L) else null
            }
            .toMap()
        return UserInfo(
            upload = fields["upload"] ?: 0,
            download = fields["download"] ?: 0,
            total = fields["total"] ?: 0,
            expire = fields["expire"] ?: 0,
        )
    }

    private companion object {
        const val TIMEOUT_SECONDS = 20L
    }
}

/**
 * Strips the User-Agent [okhttp3.internal.http.BridgeInterceptor] adds by default, for requests
 * tagged to omit it — a *network* interceptor, so it runs after BridgeInterceptor (an application
 * interceptor) has already added the default.
 */
private object OmitUserAgentInterceptor : Interceptor {
    override fun intercept(chain: Interceptor.Chain): Response {
        val request = chain.request()
        if (request.tag(OmitUserAgentInterceptor::class.java) == null) return chain.proceed(request)
        return chain.proceed(request.newBuilder().removeHeader("User-Agent").build())
    }
}
