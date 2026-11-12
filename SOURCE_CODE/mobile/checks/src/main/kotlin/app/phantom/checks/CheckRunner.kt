package app.phantom.checks

import app.phantom.coreapi.CheckOutcome
import app.phantom.coreapi.CheckSpec
import app.phantom.coreapi.CoreApi
import app.phantom.coreapi.ProbeOutbound
import app.phantom.coreapi.Verdict

/** Where a check runs: the server's key (for results) and its ready-to-run outbound. */
data class CheckTarget(val serverKey: String, val probe: ProbeOutbound)

/**
 * Runs service checks through the core. [clock] returns the current time in **milliseconds**
 * (the same clock the auto-mode selector uses); the SAPISIDHASH signature carries seconds.
 */
class CheckRunner(private val core: CoreApi, private val clock: () -> Long) {

    /**
     * Header list as it is sent, after `ServiceCheck::ResolvedHeaders()` of the desktop: names and
     * values trimmed, a value with CR/LF or an invalid name dropped; when [sapisid] is set, a fresh
     * `Authorization: SAPISIDHASH …` plus `Origin` and `X-Origin` are added unless the check already
     * carries them (a hand-written header wins). A blank [origin] means `https://aistudio.google.com`.
     */
    fun resolveHeaders(check: CheckSpec, sapisid: String, origin: String): CheckSpec {
        val resolved = check.headers.mapNotNull { pair ->
            val name = pair.getOrNull(0)?.trim().orEmpty()
            val value = pair.getOrNull(1)?.trim().orEmpty()
            if (!isSafeHeaderName(name) || value.contains('\n') || value.contains('\r')) null
            else listOf(name, value)
        }.toMutableList()
        if (sapisid.isEmpty()) return check.copy(headers = resolved)

        val signedOrigin = origin.trim().ifEmpty { DEFAULT_ORIGIN }
        fun addIfMissing(name: String, value: String) {
            if (resolved.none { it[0].equals(name, ignoreCase = true) }) resolved += listOf(name, value)
        }
        addIfMissing("Authorization", SapisidHash.header(sapisid, signedOrigin, clock() / 1000))
        addIfMissing("Origin", signedOrigin)
        addIfMissing("X-Origin", signedOrigin)
        return check.copy(headers = resolved)
    }

    /** A core error is reported as UNREACHABLE with the error text — never as a verdict that could pass. */
    suspend fun run(check: CheckSpec, sapisid: String, origin: String, target: CheckTarget): CheckOutcome {
        val spec = resolveHeaders(check, sapisid, origin).let { it.copy(rules = KnownFalseRules.repair(it.rules)) }
        return core.serviceCheck(target.probe, spec).getOrElse { e ->
            CheckOutcome(Verdict.UNREACHABLE, matchedRule = "", status = 0, error = e.message ?: e.toString())
        }
    }

    private companion object {
        const val DEFAULT_ORIGIN = "https://aistudio.google.com"

        /** RFC 7230 token. */
        fun isSafeHeaderName(name: String): Boolean =
            name.isNotEmpty() && name.all { it in 'a'..'z' || it in 'A'..'Z' || it in '0'..'9' || it in "!#$%&'*+-.^_`|~" }
    }
}
