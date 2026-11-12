package app.phantom.sub.merge

import app.phantom.config.IdentityKey
import app.phantom.config.parse.ParseResult
import app.phantom.data.entity.ServerEntity

data class MergeResult(
    val added: Int,
    val updated: Int,
    val removed: Int,
    val unparsed: List<String>,
    val removedIds: List<Long>,
)

/**
 * Merges a freshly-parsed subscription body into the servers already stored for it, matching by
 * identityKey (spec 5.2 step 4, 5.3) so latency/speed/exit measurements and check results survive
 * a rename or a reordered query string. Duplicate keys within one body collapse into a single
 * server. A body from which nothing parsed at all (garbled or rate-limited, but not HTML — the
 * fetcher already turns HTML into [app.phantom.sub.fetch.FetchResult.Error]) leaves the existing
 * servers untouched instead of wiping the subscription.
 */
object SubscriptionMerger {
    fun merge(existing: List<ServerEntity>, parsed: List<ParseResult>, subscriptionId: Long): Pair<List<ServerEntity>, MergeResult> {
        val unparsed = parsed.filterIsInstance<ParseResult.Failed>().map { it.link }
        val okResults = parsed.filterIsInstance<ParseResult.Ok>()

        if (okResults.isEmpty()) {
            return existing to MergeResult(added = 0, updated = 0, removed = 0, unparsed = unparsed, removedIds = emptyList())
        }

        val byKey = LinkedHashMap<String, ParseResult.Ok>()
        for (ok in okResults) byKey.putIfAbsent(IdentityKey.of(ok.spec), ok)

        val existingByKey = existing.associateBy { it.identityKey }

        var added = 0
        var updated = 0
        val merged = ArrayList<ServerEntity>(byKey.size)

        for ((key, ok) in byKey) {
            val old = existingByKey[key]
            if (old != null) {
                merged += old.copy(name = ok.spec.name, link = ok.link, spec = ok.spec)
                updated++
            } else {
                merged += ServerEntity(subscriptionId = subscriptionId, name = ok.spec.name, link = ok.link, spec = ok.spec, identityKey = key)
                added++
            }
        }

        val removedEntities = existing.filter { it.identityKey !in byKey.keys }

        return merged to MergeResult(
            added = added,
            updated = updated,
            removed = removedEntities.size,
            unparsed = unparsed,
            removedIds = removedEntities.map { it.id },
        )
    }
}
