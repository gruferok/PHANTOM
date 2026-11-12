package app.phantom.sub.identity

import app.phantom.data.entity.FieldMode
import app.phantom.data.entity.IdentityEntity
import app.phantom.data.entity.IdentityField

/**
 * What a subscription request actually carries once an identity has been resolved against
 * device defaults. `userAgent == null` means "send nothing for User-Agent" (OkHttp then falls
 * back to its own default).
 */
data class ResolvedIdentity(
    val userAgent: String?,
    val headers: List<Pair<String, String>>,
    val urlParams: List<Pair<String, String>>,
)

/**
 * Resolves a [IdentityEntity] against [DeviceDefaults] into concrete request headers (spec 5.1).
 * Semantics mirror `include/database/entities/SubIdentity.h` / `SubIdentity.cpp`, with one
 * difference: the phone has no global "send device headers" switch, so INHERIT always sends the
 * device value — OMIT plays the role the desktop's global toggle used to.
 */
object IdentityResolver {
    /** Longest value sent in a header or URL param; matches `SubIdentity::kMaxValueLength`. */
    const val MAX_VALUE = 1000

    fun resolve(identity: IdentityEntity?, device: DeviceDefaults): ResolvedIdentity {
        if (identity == null) {
            // No identity assigned: only the default User-Agent goes out, nothing else
            // (spec 5.1: "subscription without an identity sends only the default UA").
            return ResolvedIdentity(userAgent = device.userAgent, headers = emptyList(), urlParams = emptyList())
        }

        val userAgent = resolveField(identity.userAgent, device.userAgent)

        val headers = mutableListOf<Pair<String, String>>()
        resolveField(identity.hwid, device.hwid)?.let { headers += "x-hwid" to it }
        resolveField(identity.os, device.os)?.let { headers += "x-device-os" to it }
        resolveField(identity.osVersion, device.osVersion)?.let { headers += "x-ver-os" to it }
        resolveField(identity.model, device.model)?.let { headers += "x-device-model" to it }

        for (pair in identity.extraHeaders) {
            val name = pair.getOrNull(0) ?: continue
            val value = pair.getOrNull(1) ?: continue
            if (isSafeName(name) && isSafeValue(value)) headers += name to value
        }

        val urlParams = mutableListOf<Pair<String, String>>()
        for (pair in identity.urlParams) {
            val name = pair.getOrNull(0) ?: continue
            val value = pair.getOrNull(1) ?: continue
            if (name.isNotEmpty() && isSafeValue(name) && isSafeValue(value)) urlParams += name to value
        }

        return ResolvedIdentity(userAgent, headers, urlParams)
    }

    /**
     * Rejects over-long values and anything outside tab and printable US-ASCII (0x20-0x7E). That
     * already excludes CR/LF (a value carrying a newline would split the request); it also
     * excludes non-ASCII text (e.g. Cyrillic) — the desktop can send UTF-8 headers, OkHttp
     * can't, so those values are dropped here rather than crashing the fetch later.
     */
    fun isSafeValue(v: String): Boolean = v.length < MAX_VALUE && v.all { it == '\t' || it in ' '..'~' }

    /** ASCII token subset this app accepts for header names: `A-Za-z0-9`, `-`, `_`. */
    fun isSafeName(n: String): Boolean =
        n.isNotEmpty() && n.length < MAX_VALUE &&
            n.all { it in 'a'..'z' || it in 'A'..'Z' || it in '0'..'9' || it == '-' || it == '_' }

    /** Appends [params] to [url]'s query string; never replaces what's already there. */
    fun applyUrlParams(url: String, params: List<Pair<String, String>>): String {
        if (params.isEmpty()) return url
        val separator = if (url.contains('?')) "&" else "?"
        val query = params.joinToString("&") { (name, value) -> "${encode(name)}=${encode(value)}" }
        return url + separator + query
    }

    private fun encode(s: String): String = java.net.URLEncoder.encode(s, "UTF-8")

    private fun resolveField(field: IdentityField, inherited: String): String? {
        val value = when (field.mode) {
            FieldMode.OMIT -> return null
            FieldMode.CUSTOM -> field.value
            FieldMode.INHERIT -> inherited
        }
        return if (value.isNotEmpty() && isSafeValue(value)) value else null
    }
}
