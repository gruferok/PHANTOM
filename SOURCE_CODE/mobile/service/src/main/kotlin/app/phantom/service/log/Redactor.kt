package app.phantom.service.log

/**
 * Masks secrets before a line reaches [EventLog], [CoreLogBuffer] or a
 * shared log export (spec section 11, global constraint on secrets):
 * `authSapisid`, the `Cookie`/`Authorization` headers, subscription URL
 * query strings, and UUIDs that identify a server/link.
 *
 * Operates on a single log line; callers pass one line at a time.
 */
object Redactor {
    // "Cookie: ..." / "Authorization: ..." — the whole value is secret, mask all of it.
    private val header = Regex("""(?i)\b(cookie|authorization)(\s*:\s*).*""")

    // authSapisid=... or authSapisid: ... (service check config, logged as JSON or key=value).
    private val authSapisid = Regex("""(?i)(authSapisid)(\s*[:=]\s*)\S+""")

    // JSON-quoted form of the same three keys: "Authorization": "...", "Cookie": "...",
    // {"authSapisid":"..."} — a config or a core error can echo a whole ServiceCheck as JSON.
    // Only the value (second quoted string) is masked; the key stays so the line still reads.
    private val jsonKey = Regex("""(?i)"(cookie|authorization|authSapisid)"(\s*:\s*)"[^"]*"""")

    // Any http(s) URL with a query string — subscription URLs carry the auth token there.
    private val urlQuery = Regex("""(https?://[^\s?]+)\?\S*""")

    // Standard 8-4-4-4-12 UUID, e.g. the user id in a vless:// link.
    private val uuid = Regex("""(?i)\b[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\b""")

    fun redact(line: String): String {
        var out = header.replace(line) { m -> m.groupValues[1] + m.groupValues[2] + "***" }
        out = authSapisid.replace(out) { m -> m.groupValues[1] + m.groupValues[2] + "***" }
        out = jsonKey.replace(out) { m -> "\"${m.groupValues[1]}\"" + m.groupValues[2] + "\"***\"" }
        out = urlQuery.replace(out) { m -> m.groupValues[1] + "?***" }
        out = uuid.replace(out, "***")
        return out
    }
}
