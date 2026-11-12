package app.phantom.auto

/** Exit country from Cloudflare's trace page (`key=value` lines, `loc=` and `ip=`). */
object ExitCountry {
    const val TRACE_URL = "https://www.cloudflare.com/cdn-cgi/trace"

    /**
     * null when there is no usable `loc=` — including Cloudflare's `XX` ("unknown"), because an
     * unknown exit must be rejected, not passed. [at] is stamped onto the result.
     */
    fun parse(body: String, at: Long = 0): CachedExit? {
        val fields = body.lineSequence()
            .mapNotNull { line -> line.trim().split('=', limit = 2).takeIf { it.size == 2 } }
            .associate { (k, v) -> k.trim() to v.trim() }
        val loc = fields["loc"]?.uppercase().orEmpty()
        if (loc.length != 2 || !loc.all { it in 'A'..'Z' } || loc == "XX") return null
        return CachedExit(country = loc, ip = fields["ip"].orEmpty(), at = at)
    }
}
