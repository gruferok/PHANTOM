package app.phantom.sub.bundle

import app.phantom.checks.KnownFalseRules
import app.phantom.config.IdentityKey
import app.phantom.config.parse.LinkParser
import app.phantom.config.parse.ParseResult
import app.phantom.config.route.RouteSpec
import app.phantom.config.route.RuleSpec
import app.phantom.data.entity.FieldMode
import app.phantom.data.entity.IdentityEntity
import app.phantom.data.entity.IdentityField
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
import kotlinx.coroutines.flow.first

/** `server:<key>` outbound prefix used inside a bundle's [RuleSpec.outbound] (`docs/mobile/bundle-v1.md` 3.5). */
private const val SERVER_OUTBOUND_PREFIX = "server:"

/**
 * Imports a [Bundle] (spec 9.1): matches subscriptions by URL, service checks and route profiles
 * by name — a match is updated in place, everything else is inserted. [preview] computes what
 * [apply] would do without writing anything; [apply] does the same computation, then writes it
 * and returns it.
 *
 * `apply` runs every write through [runner] (a [TransactionRunner], backed by Room's
 * `withTransaction` in production) in one call, so a bundle either lands in full or not at all —
 * a failure partway through (say, `applyChecks`) leaves none of the subscriptions/servers/route
 * profiles this call would otherwise have added or replaced.
 *
 * [setActiveRoute] is a seam over [app.phantom.data.SettingsStore.setActiveRoute] rather than the
 * concrete `SettingsStore` itself: `SettingsStore` wraps DataStore Preferences, which needs a real
 * `Context`/file and has no JVM-unit-test path in this codebase (see `:data`'s `SettingsStoreTest`,
 * androidTest-only). A method reference (`settingsStore::setActiveRoute`) satisfies this at the
 * call site; a lambda that records calls satisfies it in tests.
 */
class BundleImporter(
    private val identityRepo: IdentityRepo,
    private val subscriptionRepo: SubscriptionRepo,
    private val serverRepo: ServerRepo,
    private val routeRepo: RouteRepo,
    private val checkRepo: CheckRepo,
    private val runner: TransactionRunner,
    private val setActiveRoute: suspend (Long) -> Unit,
) {
    suspend fun preview(b: Bundle): ImportPreview = buildPreview(b)

    suspend fun apply(b: Bundle): ImportPreview {
        val preview = buildPreview(b)

        runner.run {
            val identityIdByKey = applyIdentities(b)
            applySubscriptions(b, identityIdByKey)
            val serverIdByKey = applyRuleServers(b)
            applyRouteProfiles(b, serverIdByKey)
            applyChecks(b)
        }

        return preview
    }

    private suspend fun buildPreview(b: Bundle): ImportPreview {
        val existingSubUrls = subscriptionRepo.observeAll().first().map { it.url }.toSet()
        val existingRouteNames = routeRepo.observeAll().first().map { it.name }.toSet()
        val existingCheckNames = checkRepo.observeChecks().first().map { it.name }.toSet()

        val warnings = mutableListOf<String>()
        b.subscriptions.duplicatesBy { it.url }.forEach { (dup, first) ->
            warnings += "Подписка «${dup.name}» пропущена: тот же адрес, что у «${first.name}»"
        }
        b.serviceChecks.duplicatesBy { it.name }.forEach { (dup, _) ->
            warnings += "Проверка «${dup.name}» встречается в пакете дважды — взята первая"
        }

        val newSubs = mutableListOf<String>()
        val replacedSubs = mutableListOf<String>()
        for (sub in b.uniqueSubscriptions()) {
            if (sub.url in existingSubUrls) replacedSubs += sub.name else newSubs += sub.name
        }

        val newRoutes = mutableListOf<String>()
        val replacedRoutes = mutableListOf<String>()
        for (route in b.routeProfiles) {
            if (route.name in existingRouteNames) replacedRoutes += route.name else newRoutes += route.name
        }

        val newChecks = mutableListOf<String>()
        val replacedChecks = mutableListOf<String>()
        for (check in b.uniqueChecks()) {
            if (check.name in existingCheckNames) replacedChecks += check.name else newChecks += check.name
            if (KnownFalseRules.repair(check.rules) != check.rules) {
                warnings += "Проверка «${check.name}»: исправлено ложное правило API_KEY_INVALID → unknown"
            }
        }

        val serverByKey = b.servers.associateBy { it.key }
        for (route in b.routeProfiles) {
            for (rule in route.rules) {
                val key = rule.outbound.removePrefix(SERVER_OUTBOUND_PREFIX)
                if (key == rule.outbound) continue // not a server: outbound
                val server = serverByKey[key]
                when {
                    server == null ->
                        warnings += "Профиль «${route.name}», правило «${rule.name}»: сервер «$key» не найден в пакете"
                    LinkParser.parse(server.link) !is ParseResult.Ok ->
                        warnings += "Сервер «${server.name}»: ссылка не разобрана"
                }
            }
        }

        return ImportPreview(newSubs, replacedSubs, newChecks, replacedChecks, newRoutes, replacedRoutes, warnings)
    }

    /** Upserts identities by name, returning the bundle `key` -> stored id map for [applySubscriptions]. */
    private suspend fun applyIdentities(b: Bundle): Map<String, Long> {
        val existingByName = identityRepo.observeAll().first().associateBy { it.name }
        val idByKey = mutableMapOf<String, Long>()
        for (identity in b.identities) {
            val entity = IdentityEntity(
                name = identity.name,
                userAgent = identity.userAgent.toEntityField(),
                hwid = identity.hwid.toEntityField(),
                os = identity.os.toEntityField(),
                osVersion = identity.osVersion.toEntityField(),
                model = identity.model.toEntityField(),
                extraHeaders = identity.extraHeaders,
                urlParams = identity.urlParams,
            )
            val existing = existingByName[identity.name]
            idByKey[identity.key] = if (existing != null) {
                identityRepo.update(entity.copy(id = existing.id))
                existing.id
            } else {
                identityRepo.insert(entity)
            }
        }
        return idByKey
    }

    /** Upserts subscriptions by URL. Never touches [ServerEntity] rows — those belong to
     * `SubscriptionUpdater.update`, called separately after import (spec 9.1), so a subscription's
     * measurements survive a reimport that only replaces its name/identity/interval. */
    private suspend fun applySubscriptions(b: Bundle, identityIdByKey: Map<String, Long>) {
        val existingByUrl = subscriptionRepo.observeAll().first().associateBy { it.url }
        for (sub in b.uniqueSubscriptions()) {
            val identityId = sub.identity?.let { identityIdByKey[it] }
            val existing = existingByUrl[sub.url]
            if (existing != null) {
                subscriptionRepo.update(
                    existing.copy(name = sub.name, identityId = identityId, autoUpdateHours = sub.autoUpdateHours),
                )
            } else {
                subscriptionRepo.insert(
                    SubscriptionEntity(name = sub.name, url = sub.url, identityId = identityId, autoUpdateHours = sub.autoUpdateHours),
                )
            }
        }
    }

    /** Upserts "from rules" servers ([ServerEntity.fromRules]), matched by identityKey like a
     * subscription merge (spec 5.3) so reimporting the same server doesn't duplicate it. A link
     * that fails to parse is skipped — [buildPreview] already warned about it. Returns the bundle
     * `key` -> stored id map for [applyRouteProfiles]. */
    private suspend fun applyRuleServers(b: Bundle): Map<String, Long> {
        val existingByIdentityKey = serverRepo.observeAll().first()
            .filter { it.subscriptionId == null && it.fromRules }
            .associateBy { it.identityKey }
        val idByKey = mutableMapOf<String, Long>()
        for (server in b.servers) {
            val parsed = LinkParser.parse(server.link)
            if (parsed !is ParseResult.Ok) continue
            val identityKey = IdentityKey.of(parsed.spec)
            val existing = existingByIdentityKey[identityKey]
            idByKey[server.key] = if (existing != null) {
                serverRepo.update(existing.copy(name = server.name, link = server.link, spec = parsed.spec))
                existing.id
            } else {
                serverRepo.insert(
                    ServerEntity(
                        subscriptionId = null,
                        name = server.name,
                        link = server.link,
                        spec = parsed.spec,
                        identityKey = identityKey,
                        fromRules = true,
                    ),
                )
            }
        }
        return idByKey
    }

    /** Upserts route profiles by name, rewriting each rule's `server:<key>` outbound to
     * `server:<id>` (spec 9.1); a key this bundle didn't resolve a server for falls back to
     * `proxy` (already warned about in [buildPreview]). Marks the one `active` profile, if any,
     * active via [setActiveRoute]. */
    private suspend fun applyRouteProfiles(b: Bundle, serverIdByKey: Map<String, Long>) {
        val existingByName = routeRepo.observeAll().first().associateBy { it.name }
        var activeId: Long? = null
        for (route in b.routeProfiles) {
            val rules = route.rules.map { it.resolveServerOutbound(serverIdByKey) }
            val spec = RouteSpec(rules = rules, final = route.final)
            val existing = existingByName[route.name]
            val id = if (existing != null) {
                // Only the rules/final/skipped a bundle actually carries are replaced; an existing
                // profile's own remoteUrl/autoUpdate (task 13 step 3) is left as the user set it.
                routeRepo.update(existing.copy(route = spec, skipped = route.skipped))
                existing.id
            } else {
                routeRepo.insert(RouteProfileEntity(name = route.name, route = spec, skipped = route.skipped))
            }
            if (route.active) activeId = id
        }
        activeId?.let { setActiveRoute(it) }
    }

    /** Upserts service checks by name, repairing known-false rules on the way in (spec 8) so a
     * verdict of `unknown` — never a pass — is what ends up stored. */
    private suspend fun applyChecks(b: Bundle) {
        val existingByName = checkRepo.observeChecks().first().associateBy { it.name }
        for (check in b.uniqueChecks()) {
            val entity = ServiceCheckEntity(
                name = check.name,
                url = check.url,
                method = check.method,
                headers = check.headers,
                body = check.body,
                rules = KnownFalseRules.repair(check.rules),
                defaultVerdict = check.defaultVerdict,
                timeoutMs = check.timeoutMs,
                authSapisid = check.authSapisid,
                authOrigin = check.authOrigin,
            )
            val existing = existingByName[check.name]
            if (existing != null) checkRepo.updateCheck(entity.copy(id = existing.id)) else checkRepo.insertCheck(entity)
        }
    }
}

/** The phone keeps one subscription per URL and one check per name (unique indices in `:data`),
 * while the desktop can export two of either — its «(copy)» of a subscription keeps the URL.
 * Inserting the second one aborted the whole import on the UNIQUE constraint; the first one in
 * the bundle wins instead, and [BundleImporter.preview] lists the rest in its warnings. */
private fun Bundle.uniqueSubscriptions(): List<BundleSubscription> = subscriptions.distinctBy { it.url }

private fun Bundle.uniqueChecks(): List<BundleCheck> = serviceChecks.distinctBy { it.name }

/** Every item whose [key] an earlier item already has, paired with that earlier item. */
private fun <T, K> List<T>.duplicatesBy(key: (T) -> K): List<Pair<T, T>> {
    val firstByKey = mutableMapOf<K, T>()
    val duplicates = mutableListOf<Pair<T, T>>()
    for (item in this) {
        val k = key(item)
        if (k in firstByKey) duplicates += item to firstByKey.getValue(k) else firstByKey[k] = item
    }
    return duplicates
}

private fun RuleSpec.resolveServerOutbound(serverIdByKey: Map<String, Long>): RuleSpec {
    val key = outbound.removePrefix(SERVER_OUTBOUND_PREFIX)
    if (key == outbound) return this // not a server: outbound
    val id = serverIdByKey[key] ?: return copy(outbound = "proxy")
    return copy(outbound = "$SERVER_OUTBOUND_PREFIX$id")
}

private fun BundleIdentityField.toEntityField(): IdentityField = IdentityField(
    mode = when (mode) {
        BundleFieldMode.INHERIT -> FieldMode.INHERIT
        BundleFieldMode.OMIT -> FieldMode.OMIT
        BundleFieldMode.CUSTOM -> FieldMode.CUSTOM
    },
    value = value,
)
