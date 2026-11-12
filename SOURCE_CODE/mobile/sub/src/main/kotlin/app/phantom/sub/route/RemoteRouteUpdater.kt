package app.phantom.sub.route

import app.phantom.config.io.readBytesLimited
import app.phantom.config.route.RouteSpec
import app.phantom.data.repo.RouteRepo
import java.io.IOException
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request

/**
 * Updates one remote routing profile (spec 9.1 `phantom://remoteroute/…`, task 13 step 3):
 * downloads [app.phantom.data.entity.RouteProfileEntity.remoteUrl] and parses it the way the
 * desktop's own remote-profile updater does (`RouteUpdate::UpdateProfile`,
 * `src/configs/sub/RouteUpdater.cpp`) — `phantom://route/…`, base64, or bare JSON, via
 * [DesktopRouteFormat] — then replaces the profile's rules. A download or parse failure leaves
 * the stored rules untouched and reports [Result.failure] instead of clearing the profile.
 *
 * Editing a remote profile by hand only lasts until the next [update] overwrites it again; the
 * editor (task 12/14) is expected to warn about that, not this class.
 */
class RemoteRouteUpdater(
    http: OkHttpClient,
    private val repo: RouteRepo,
    private val maxBodyBytes: Int = 16 * 1024 * 1024,
) {
    private val http = http.newBuilder().callTimeout(20, TimeUnit.SECONDS).build()
    /** Returns the rule count of the profile after the update. */
    suspend fun update(profileId: Long): Result<Int> {
        val profile = repo.getById(profileId)
            ?: return Result.failure(NoSuchElementException("route profile $profileId not found"))
        val url = profile.remoteUrl?.trim()
        if (url.isNullOrEmpty()) return Result.failure(IllegalStateException("profile has no remote URL"))

        val body = fetch(url).getOrElse { return Result.failure(it) }
        val parsed = DesktopRouteFormat.parse(body).getOrElse { return Result.failure(it) }

        val spec = RouteSpec(rules = parsed.rules, final = parsed.final)
        // Adopt the remote name only when the profile doesn't have one yet — a name the user
        // already chose survives updates (mirrors RouteUpdate::UpdateProfile).
        val name = if (profile.name.isBlank() && parsed.name.isNotBlank()) parsed.name else profile.name
        repo.update(profile.copy(name = name, route = spec, skipped = parsed.skipped))

        return Result.success(parsed.rules.size)
    }

    private suspend fun fetch(url: String): Result<String> = withContext(Dispatchers.IO) {
        try {
            val request = Request.Builder().url(url).build()
            http.newCall(request).execute().use { response ->
                if (!response.isSuccessful) return@use Result.failure(IOException("HTTP ${response.code}"))
                val responseBody = response.body ?: return@use Result.failure(IOException("empty response"))
                if (responseBody.contentLength() > maxBodyBytes) {
                    return@use Result.failure(IOException("route profile exceeds $maxBodyBytes bytes"))
                }
                val bytes = responseBody.byteStream().use { it.readBytesLimited(maxBodyBytes) }
                val text = bytes.toString(Charsets.UTF_8)
                if (text.isEmpty()) Result.failure(IOException("empty response")) else Result.success(text)
            }
        } catch (e: IOException) {
            Result.failure(e)
        }
    }
}
