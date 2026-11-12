package app.phantom.sub

import app.phantom.config.IdentityKey
import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.config.parse.ParseResult
import app.phantom.data.entity.ServerEntity
import app.phantom.sub.merge.SubscriptionMerger
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class SubscriptionMergerTest {
    private fun spec(address: String, name: String = "s") =
        ServerSpec(protocol = "vless", name = name, address = address, port = 443, core = CoreKind.SINGBOX, uuid = "u-$address")

    private fun ok(spec: ServerSpec, link: String = "vless://${spec.address}") = ParseResult.Ok(spec, link)

    private fun existingServer(id: Long, spec: ServerSpec, latencyMs: Int = 0, exitCountry: String? = null) = ServerEntity(
        id = id,
        subscriptionId = 1,
        name = spec.name,
        link = "",
        spec = spec,
        identityKey = IdentityKey.of(spec),
        latencyMs = latencyMs,
        exitCountry = exitCountry,
    )

    @Test fun matchedServerKeepsMeasurements() {
        val k1 = spec("1.1.1.1")
        val existing = listOf(existingServer(id = 1, spec = k1, latencyMs = 120, exitCountry = "NL"))
        val renamed = k1.copy(name = "new-name")

        val (result, mergeResult) = SubscriptionMerger.merge(existing, listOf(ok(renamed, "vless://new-link")), subscriptionId = 1)

        assertEquals(1, mergeResult.updated)
        assertEquals(1, result.size)
        assertEquals(120, result[0].latencyMs)
        assertEquals("NL", result[0].exitCountry)
        assertEquals("new-name", result[0].name)
        assertEquals("vless://new-link", result[0].link)
    }

    @Test fun vanishedServerRemoved() {
        val k1 = spec("1.1.1.1")
        val k2 = spec("2.2.2.2")
        val existing = listOf(existingServer(id = 1, spec = k1), existingServer(id = 2, spec = k2))

        val (result, mergeResult) = SubscriptionMerger.merge(existing, listOf(ok(k1)), subscriptionId = 1)

        assertEquals(1, mergeResult.removed)
        assertEquals(listOf(2L), mergeResult.removedIds)
        assertEquals(1, result.size)
    }

    @Test fun mergeKeepsServersWhenBodyHalfBroken() {
        val k1 = spec("1.1.1.1")
        val k2 = spec("2.2.2.2")
        val existing = listOf(existingServer(id = 1, spec = k1), existingServer(id = 2, spec = k2))
        val parsed = listOf(
            ok(k1),
            ParseResult.Failed("bad1", "x"),
            ParseResult.Failed("bad2", "x"),
            ParseResult.Failed("bad3", "x"),
        )

        val (result, mergeResult) = SubscriptionMerger.merge(existing, parsed, subscriptionId = 1)

        assertEquals(3, mergeResult.unparsed.size)
        assertTrue(result.any { it.identityKey == IdentityKey.of(k1) })
        assertEquals(1, mergeResult.removed)
    }

    @Test fun emptyParsedWithFailuresRemovesNothing() {
        val k1 = spec("1.1.1.1")
        val k2 = spec("2.2.2.2")
        val existing = listOf(existingServer(id = 1, spec = k1), existingServer(id = 2, spec = k2))
        val parsed = listOf(ParseResult.Failed("bad1", "x"), ParseResult.Failed("bad2", "x"))

        val (result, mergeResult) = SubscriptionMerger.merge(existing, parsed, subscriptionId = 1)

        assertEquals(0, mergeResult.removed)
        assertEquals(2, result.size)
    }

    @Test fun duplicateKeysInOneBodyCollapse() {
        val k1 = spec("1.1.1.1")

        val (result, mergeResult) = SubscriptionMerger.merge(
            emptyList(),
            listOf(ok(k1), ok(k1.copy(name = "dup"))),
            subscriptionId = 1,
        )

        assertEquals(1, mergeResult.added)
        assertEquals(1, result.size)
    }
}
