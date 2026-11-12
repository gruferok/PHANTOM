package app.phantom.sub.bundle

import app.phantom.config.model.CoreKind
import app.phantom.config.model.ServerSpec
import app.phantom.config.route.RuleSpec
import app.phantom.data.entity.CheckResultEntity
import app.phantom.data.entity.FieldMode
import app.phantom.data.entity.IdentityEntity
import app.phantom.data.entity.RouteProfileEntity
import app.phantom.data.entity.ServerEntity
import app.phantom.data.entity.ServiceCheckEntity
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.data.repo.CheckRepo
import app.phantom.data.repo.IdentityRepo
import app.phantom.data.repo.RouteRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.data.repo.SubscriptionRepo
import app.phantom.data.repo.TransactionRunner
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class BundleImporterTest {
    private val fixture = BundleCodec.decode(javaClass.getResource("/bundle-v1.json")!!.readText()).getOrThrow()

    private lateinit var identityRepo: FakeIdentityRepo
    private lateinit var subscriptionRepo: FakeSubscriptionRepo
    private lateinit var serverRepo: FakeServerRepo
    private lateinit var routeRepo: FakeRouteRepo
    private lateinit var checkRepo: FakeCheckRepo
    private lateinit var runner: FakeTransactionRunner
    private var activeRouteId: Long? = null

    @Before fun setUp() {
        identityRepo = FakeIdentityRepo(mutableMapOf())
        subscriptionRepo = FakeSubscriptionRepo(mutableMapOf())
        serverRepo = FakeServerRepo(mutableMapOf())
        routeRepo = FakeRouteRepo(mutableMapOf())
        checkRepo = FakeCheckRepo(mutableMapOf())
        runner = FakeTransactionRunner(identityRepo, subscriptionRepo, serverRepo, routeRepo, checkRepo)
        activeRouteId = null
    }

    private fun importer() =
        BundleImporter(identityRepo, subscriptionRepo, serverRepo, routeRepo, checkRepo, runner) { id -> activeRouteId = id }

    private fun someSpec() = ServerSpec(protocol = "vless", name = "s", address = "1.1.1.1", port = 443, core = CoreKind.SINGBOX, uuid = "u")

    @Test fun reimportReplacesByUrlWithoutDuplicates() = runTest {
        val importer = importer()
        importer.apply(fixture)
        importer.apply(fixture)
        assertEquals(2, subscriptionRepo.byId.size)
    }

    @Test fun reimportKeepsServerMeasurements() = runTest {
        val importer = importer()
        importer.apply(fixture)
        val subId = subscriptionRepo.byId.values.first { it.url == fixture.subscriptions[0].url }.id

        // Simulate what SubscriptionUpdater.update would do after import (task 13 step 4): a
        // server for this subscription, with a latency measurement already on it.
        val serverId = serverRepo.insert(
            ServerEntity(subscriptionId = subId, name = "srv", link = "vless://x", spec = someSpec(), identityKey = "k1", latencyMs = 42),
        )
        val serverCountBeforeReimport = serverRepo.byId.size

        importer.apply(fixture)

        val stored = serverRepo.byId.getValue(serverId)
        assertEquals(42, stored.latencyMs)
        assertEquals(subId, stored.subscriptionId)
        // BundleImporter never touches ServerEntity rows for a subscription (task 13 step 4: that's
        // SubscriptionUpdater's job) — a reimport shouldn't add or remove any, including the
        // fixture's own "from rules" server (`s1`), which the first apply() already created.
        assertEquals(serverCountBeforeReimport, serverRepo.byId.size)
    }

    @Test fun ruleServerLinkedByKey() = runTest {
        importer().apply(fixture)

        val route = routeRepo.byId.values.first { it.name == "Default" }
        val rule = route.route.rules.first { it.name == "via rule server" }
        assertTrue(rule.outbound.startsWith("server:"))

        val serverId = rule.outbound.removePrefix("server:").toLong()
        val server = serverRepo.byId.getValue(serverId)
        assertTrue(server.fromRules)
        assertNull(server.subscriptionId)
        assertEquals("NL rule server", server.name)
    }

    @Test fun apiKeyInvalidOkIsRepaired() = runTest {
        val preview = importer().apply(fixture)

        val check = checkRepo.checks.values.first { it.name == "Google AI Studio" }
        val rule = check.rules.first { it.match == "body_contains" && it.value == "API_KEY_INVALID" }
        assertEquals("unknown", rule.verdict)
        assertTrue(preview.warnings.any { it.contains("API_KEY_INVALID") })
    }

    @Test fun activeProfileBecomesActive() = runTest {
        importer().apply(fixture)

        val route = routeRepo.byId.values.first { it.name == "Default" }
        assertEquals(route.id, activeRouteId)
    }

    @Test fun subscriptionGetsResolvedIdentity() = runTest {
        importer().apply(fixture)

        val subA = subscriptionRepo.byId.values.first { it.name == "Provider A" }
        val subB = subscriptionRepo.byId.values.first { it.name == "Provider B" }
        assertNull(subB.identityId)

        val identity = identityRepo.byId.getValue(subA.identityId!!)
        assertEquals("v2RayTun (Android)", identity.name)
        assertEquals(FieldMode.CUSTOM, identity.userAgent.mode)
        assertEquals("v2raytun/android", identity.userAgent.value)
    }

    @Test fun previewListsNewOnFirstImportAndReplacedOnSecond() = runTest {
        val importer = importer()

        val firstPreview = importer.preview(fixture)
        assertEquals(listOf("Provider A", "Provider B"), firstPreview.newSubs)
        assertTrue(firstPreview.replacedSubs.isEmpty())
        assertEquals(listOf("Default"), firstPreview.newRoutes)
        assertEquals(listOf("Google AI Studio", "Google AI Studio (session)"), firstPreview.newChecks)

        importer.apply(fixture)
        val secondPreview = importer.preview(fixture)

        assertTrue(secondPreview.newSubs.isEmpty())
        assertEquals(listOf("Provider A", "Provider B"), secondPreview.replacedSubs)
        assertEquals(listOf("Default"), secondPreview.replacedRoutes)
    }

    @Test fun previewWarnsAboutMissingServerKey() = runTest {
        val bundle = Bundle(
            version = 1,
            exportedAt = "2026-09-23T12:00:00Z",
            routeProfiles = listOf(BundleRouteProfile(name = "P", rules = listOf(RuleSpec(name = "bad", outbound = "server:missing")))),
        )

        val preview = importer().preview(bundle)

        assertTrue(preview.warnings.any { it.contains("missing") })
    }

    @Test fun applyFallsBackToProxyForUnresolvedServerKey() = runTest {
        val bundle = Bundle(
            version = 1,
            exportedAt = "2026-09-23T12:00:00Z",
            routeProfiles = listOf(BundleRouteProfile(name = "P", rules = listOf(RuleSpec(name = "bad", outbound = "server:missing")))),
        )

        importer().apply(bundle)

        val stored = routeRepo.byId.values.first { it.name == "P" }
        assertEquals("proxy", stored.route.rules.first().outbound)
    }

    @Test fun sameSubscriptionUrlTwiceImportsTheFirstAndWarns() = runTest {
        // The desktop's «(copy)» of a subscription keeps its URL; the phone keeps one row per URL.
        val bundle = Bundle(
            version = 1,
            exportedAt = "2026-09-25T03:02:23Z",
            subscriptions = listOf(
                BundleSubscription(name = "Base", url = "https://sub.example.com/a", autoUpdateHours = 12),
                BundleSubscription(name = "Other", url = "https://sub.example.com/b"),
                BundleSubscription(name = "Base (copy)", url = "https://sub.example.com/a", autoUpdateHours = 0),
            ),
        )
        val importer = importer()

        val preview = importer.preview(bundle)
        assertEquals(listOf("Base", "Other"), preview.newSubs)
        assertTrue(preview.warnings.any { it.contains("Base (copy)") })

        importer.apply(bundle)
        assertEquals(2, subscriptionRepo.byId.size)
        val base = subscriptionRepo.byId.values.single { it.url == "https://sub.example.com/a" }
        assertEquals("Base", base.name)
        assertEquals(12, base.autoUpdateHours)

        // And again over what is already there: replaced once, no new rows.
        assertEquals(listOf("Base", "Other"), importer.preview(bundle).replacedSubs)
        importer.apply(bundle)
        assertEquals(2, subscriptionRepo.byId.size)
    }

    @Test fun sameCheckNameTwiceImportsTheFirstAndWarns() = runTest {
        val bundle = Bundle(
            version = 1,
            exportedAt = "2026-09-25T03:02:23Z",
            serviceChecks = listOf(
                BundleCheck(name = "Probe", url = "https://one.example.com"),
                BundleCheck(name = "Probe", url = "https://two.example.com"),
            ),
        )
        val importer = importer()

        val preview = importer.preview(bundle)
        assertEquals(listOf("Probe"), preview.newChecks)
        assertTrue(preview.warnings.any { it.contains("Probe") })

        importer.apply(bundle)
        assertEquals("https://one.example.com", checkRepo.checks.values.single().url)
    }

    @Test fun applyRunsAsOneTransaction() = runTest {
        importer().apply(fixture)

        assertEquals(1, runner.runCount)
    }

    @Test fun activeRouteIsPublishedAfterCommitNotInsideTransaction() = runTest {
        var insideTransaction = false
        val checkingRunner = object : TransactionRunner {
            override suspend fun <T> run(block: suspend () -> T): T {
                insideTransaction = true
                return try {
                    runner.run(block)
                } finally {
                    insideTransaction = false
                }
            }
        }
        var published = false
        val importer = BundleImporter(identityRepo, subscriptionRepo, serverRepo, routeRepo, checkRepo, checkingRunner) { id ->
            assertTrue("active route escaped the transaction before commit", !insideTransaction)
            activeRouteId = id
            published = true
        }

        importer.apply(fixture)

        assertTrue(published)
        assertTrue(activeRouteId != null)
    }

    @Test fun duplicateRouteNamesInOneBundleAreImportedOnce() = runTest {
        val first = BundleRouteProfile(name = "Duplicate", final = "direct", rules = emptyList())
        val second = BundleRouteProfile(name = "Duplicate", final = "proxy", rules = emptyList())
        val bundle = Bundle(version = 1, exportedAt = "now", routeProfiles = listOf(first, second))

        val preview = importer().apply(bundle)

        assertEquals(1, routeRepo.byId.size)
        assertEquals("direct", routeRepo.byId.values.single().route.final)
        assertEquals(listOf("Duplicate"), preview.newRoutes)
        assertTrue(preview.warnings.any { it.contains("Duplicate") })
    }

    @Test fun duplicateRuleServersInOneBundleAreImportedOnce() = runTest {
        val link = "vless://uuid@example.com:443?type=tcp"
        val bundle = Bundle(
            version = 1,
            exportedAt = "now",
            servers = listOf(
                BundleServer(key = "first", name = "One", link = link),
                BundleServer(key = "second", name = "Two", link = link),
            ),
        )

        importer().apply(bundle)

        assertEquals(1, serverRepo.byId.size)
    }

    @Test fun failureDuringApplyChecksRollsBackEverything() = runTest {
        // FakeTransactionRunner snapshots every fake repo before running the block and restores
        // them if it throws — the same all-or-nothing contract Room's withTransaction gives the
        // real RoomTransactionRunner. This only holds because BundleImporter.apply wraps every
        // apply* step (identities/subscriptions/rule servers/route profiles/checks) in exactly
        // one runner.run{} call (fix round 1, IMPORTANT #1): applyChecks runs last, so if
        // wrapping were missing or partial, the subscriptions/routes/servers written before it
        // would already be visible here.
        checkRepo.failNextInsert = true

        var threw = false
        try {
            importer().apply(fixture)
        } catch (e: IllegalStateException) {
            threw = true
        }

        assertTrue(threw)
        assertTrue(subscriptionRepo.byId.isEmpty())
        assertTrue(identityRepo.byId.isEmpty())
        assertTrue(routeRepo.byId.isEmpty())
        assertTrue(serverRepo.byId.isEmpty())
        assertTrue(checkRepo.checks.isEmpty())
        assertNull("a rolled-back route must not leak into DataStore", activeRouteId)
    }
}

private class FakeIdentityRepo(val byId: MutableMap<Long, IdentityEntity>) : IdentityRepo {
    override fun observeAll(): Flow<List<IdentityEntity>> = MutableStateFlow(byId.values.toList())
    override suspend fun getById(id: Long): IdentityEntity? = byId[id]
    override suspend fun insert(entity: IdentityEntity): Long {
        val id = (byId.keys.maxOrNull() ?: 0) + 1
        byId[id] = entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: IdentityEntity) { byId[entity.id] = entity }
    override suspend fun delete(id: Long) { byId.remove(id) }
}

/** Enforces `subscriptions.url`'s unique index like Room does — without it a bundle carrying the
 * same URL twice passed here and crashed the app on the phone. */
private class FakeSubscriptionRepo(val byId: MutableMap<Long, SubscriptionEntity>) : SubscriptionRepo {
    override fun observeAll(): Flow<List<SubscriptionEntity>> = MutableStateFlow(byId.values.toList())
    override suspend fun getById(id: Long): SubscriptionEntity? = byId[id]
    override suspend fun insert(entity: SubscriptionEntity): Long {
        check(byId.values.none { it.url == entity.url }) { "UNIQUE constraint failed: subscriptions.url" }
        val id = (byId.keys.maxOrNull() ?: 0) + 1
        byId[id] = entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: SubscriptionEntity) { byId[entity.id] = entity }
    override suspend fun delete(id: Long) { byId.remove(id) }
}

private class FakeServerRepo(val byId: MutableMap<Long, ServerEntity>) : ServerRepo {
    override fun observeAll(): Flow<List<ServerEntity>> = MutableStateFlow(byId.values.toList())
    override fun observeForSubscription(subscriptionId: Long): Flow<List<ServerEntity>> =
        MutableStateFlow(byId.values.filter { it.subscriptionId == subscriptionId })
    override suspend fun getForSubscription(subscriptionId: Long): List<ServerEntity> =
        byId.values.filter { it.subscriptionId == subscriptionId }
    override suspend fun getById(id: Long): ServerEntity? = byId[id]
    override suspend fun insert(entity: ServerEntity): Long {
        val id = (byId.keys.maxOrNull() ?: 0) + 1
        byId[id] = entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: ServerEntity) { byId[entity.id] = entity }
    override suspend fun delete(id: Long) { byId.remove(id) }
    override suspend fun deleteAll(ids: List<Long>) { ids.forEach { byId.remove(it) } }
    override suspend fun applyMerge(upserts: List<ServerEntity>, removedIds: List<Long>) {
        for (server in upserts) {
            if (byId.containsKey(server.id)) byId[server.id] = server else insert(server)
        }
        removedIds.forEach { byId.remove(it) }
    }
}

private class FakeRouteRepo(val byId: MutableMap<Long, RouteProfileEntity>) : RouteRepo {
    override fun observeAll(): Flow<List<RouteProfileEntity>> = MutableStateFlow(byId.values.toList())
    override suspend fun getById(id: Long): RouteProfileEntity? = byId[id]
    override suspend fun insert(entity: RouteProfileEntity): Long {
        val id = (byId.keys.maxOrNull() ?: 0) + 1
        byId[id] = entity.copy(id = id)
        return id
    }
    override suspend fun update(entity: RouteProfileEntity) { byId[entity.id] = entity }
    override suspend fun delete(id: Long) { byId.remove(id) }
}

private class FakeCheckRepo(val checks: MutableMap<Long, ServiceCheckEntity>) : CheckRepo {
    private val results = mutableMapOf<Long, MutableList<CheckResultEntity>>()

    /** Set by a test to make the next [insertCheck] throw, simulating a mid-`apply()` failure. */
    var failNextInsert = false

    override fun observeChecks(): Flow<List<ServiceCheckEntity>> = MutableStateFlow(checks.values.toList())
    override suspend fun getCheck(id: Long): ServiceCheckEntity? = checks[id]
    override suspend fun insertCheck(entity: ServiceCheckEntity): Long {
        if (failNextInsert) {
            failNextInsert = false
            throw IllegalStateException("simulated failure")
        }
        check(checks.values.none { it.name == entity.name }) { "UNIQUE constraint failed: service_checks.name" }
        val id = (checks.keys.maxOrNull() ?: 0) + 1
        checks[id] = entity.copy(id = id)
        return id
    }
    override suspend fun updateCheck(entity: ServiceCheckEntity) { checks[entity.id] = entity }
    override suspend fun deleteCheck(id: Long) { checks.remove(id) }
    override suspend fun recordResult(result: CheckResultEntity) {
        results.getOrPut(result.serverId) { mutableListOf() }.add(result)
    }
    override suspend fun resultsForServer(serverId: Long): List<CheckResultEntity> = results[serverId].orEmpty()
    override fun observeResultsForServer(serverId: Long): Flow<List<CheckResultEntity>> = MutableStateFlow(results[serverId].orEmpty())
}

/**
 * A [TransactionRunner] fake for a JVM unit test (`:sub` has no androidTest/Robolectric setup —
 * see `:data`'s own `SettingsStoreTest` for the same constraint on DataStore). It mimics Room's
 * `withTransaction`, but over the in-memory fakes above rather than a real Room in-memory database:
 * snapshots every fake's backing map before running the block, and restores every one of them if
 * the block throws — the same all-or-nothing guarantee, just implemented against fakes instead of
 * SQLite. [runCount] lets a test confirm `apply()` wraps its writes in exactly one [run] call.
 */
private class FakeTransactionRunner(
    private val identityRepo: FakeIdentityRepo,
    private val subscriptionRepo: FakeSubscriptionRepo,
    private val serverRepo: FakeServerRepo,
    private val routeRepo: FakeRouteRepo,
    private val checkRepo: FakeCheckRepo,
) : TransactionRunner {
    var runCount = 0

    override suspend fun <T> run(block: suspend () -> T): T {
        runCount++
        val identitiesBefore = identityRepo.byId.toMap()
        val subsBefore = subscriptionRepo.byId.toMap()
        val serversBefore = serverRepo.byId.toMap()
        val routesBefore = routeRepo.byId.toMap()
        val checksBefore = checkRepo.checks.toMap()
        try {
            return block()
        } catch (e: Throwable) {
            identityRepo.byId.apply { clear(); putAll(identitiesBefore) }
            subscriptionRepo.byId.apply { clear(); putAll(subsBefore) }
            serverRepo.byId.apply { clear(); putAll(serversBefore) }
            routeRepo.byId.apply { clear(); putAll(routesBefore) }
            checkRepo.checks.apply { clear(); putAll(checksBefore) }
            throw e
        }
    }
}
