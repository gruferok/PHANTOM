package app.phantom.sub.bundle

import app.phantom.data.entity.FieldMode
import app.phantom.data.entity.IdentityField
import app.phantom.data.repo.CheckRepo
import app.phantom.data.repo.IdentityRepo
import app.phantom.data.repo.RouteRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.data.repo.SubscriptionRepo
import java.time.Instant
import kotlinx.coroutines.flow.first

/** `server:<id>` inside a stored rule's `outbound` — the phone's own server ids, not a bundle key. */
private const val STORED_SERVER_PREFIX = "server:"

/**
 * Writes this phone's configuration as a [Bundle] — the mirror of [BundleImporter], and what makes
 * a sync go both ways: until now the phone could only read a package the desktop wrote.
 *
 * It follows the same identity rules the importer does, so what one phone exports is what the other
 * expects: a subscription is matched by URL, a route profile and a check by name, an identity by
 * name — so `key` here is the identity's name, and a subscription's `identity` is that same name.
 *
 * Two things are deliberately narrower than what is stored locally:
 *  - only `fromRules` servers travel, and only the ones a rule refers to. A server that belongs to
 *    a subscription is that subscription's own data: the peer re-downloads it by URL and its ids
 *    are different, so a `server:<id>` pointing at one cannot mean anything there.
 *  - a rule that points at such a server is left out rather than rewritten to `proxy`, because a
 *    rule that silently routes somewhere else is worse than one the user is told about. It is
 *    listed in [BundleRouteProfile.skipped] instead.
 *
 * Measurements (latency, speed, exit IP) and check results never travel: they describe this phone's
 * network this minute, and importing them would plant numbers nobody measured.
 */
class BundleExporter(
    private val identityRepo: IdentityRepo,
    private val subscriptionRepo: SubscriptionRepo,
    private val serverRepo: ServerRepo,
    private val routeRepo: RouteRepo,
    private val checkRepo: CheckRepo,
    /** The active routing profile, from `SettingsStore`; it is marked `active` in the package. */
    private val activeRouteId: suspend () -> Long?,
    private val now: () -> Instant = { Instant.now() },
) {
    suspend fun export(): Bundle {
        val identities = identityRepo.observeAll().first()
        val subscriptions = subscriptionRepo.observeAll().first()
        val servers = serverRepo.observeAll().first()
        val serversById = servers.associateBy { it.id }
        val identityNameById = identities.associate { it.id to it.name }
        val activeId = activeRouteId()

        // A server travels only if a rule of an exported profile asks for it.
        val carriedServers = linkedMapOf<String, BundleServer>()

        val routeProfiles = routeRepo.observeAll().first().map { profile ->
            val skipped = mutableListOf<String>()
            val rules = profile.route.rules.mapNotNull { rule ->
                if (!rule.outbound.startsWith(STORED_SERVER_PREFIX)) return@mapNotNull rule
                val id = rule.outbound.removePrefix(STORED_SERVER_PREFIX).toLongOrNull()
                val server = id?.let { serversById[it] }
                when {
                    server == null -> {
                        skipped += "Правило «${rule.label()}»: сервер ${rule.outbound} на этом телефоне не найден"
                        null
                    }
                    !server.fromRules -> {
                        skipped += "Правило «${rule.label()}»: сервер «${server.name}» принадлежит подписке и не переносится"
                        null
                    }
                    else -> {
                        carriedServers[server.identityKey] =
                            BundleServer(key = server.identityKey, name = server.name, link = server.link)
                        rule.copy(outbound = STORED_SERVER_PREFIX + server.identityKey)
                    }
                }
            }
            BundleRouteProfile(
                name = profile.name,
                final = profile.route.final,
                rules = rules,
                skipped = profile.skipped + skipped,
                active = profile.id == activeId,
            )
        }

        return Bundle(
            version = 1,
            exportedAt = now().toString(),
            identities = identities.map { identity ->
                BundleIdentity(
                    key = identity.name,
                    name = identity.name,
                    userAgent = identity.userAgent.toBundleField(),
                    hwid = identity.hwid.toBundleField(),
                    os = identity.os.toBundleField(),
                    osVersion = identity.osVersion.toBundleField(),
                    model = identity.model.toBundleField(),
                    extraHeaders = identity.extraHeaders,
                    urlParams = identity.urlParams,
                )
            },
            subscriptions = subscriptions.map { sub ->
                BundleSubscription(
                    name = sub.name,
                    url = sub.url,
                    identity = sub.identityId?.let { identityNameById[it] },
                    autoUpdateHours = sub.autoUpdateHours,
                )
            },
            servers = carriedServers.values.toList(),
            routeProfiles = routeProfiles,
            serviceChecks = checkRepo.observeChecks().first().map { check ->
                BundleCheck(
                    name = check.name,
                    url = check.url,
                    method = check.method,
                    headers = check.headers,
                    body = check.body,
                    rules = check.rules,
                    defaultVerdict = check.defaultVerdict,
                    timeoutMs = check.timeoutMs,
                    authSapisid = check.authSapisid,
                    authOrigin = check.authOrigin,
                )
            },
            // Auto modes are desktop-made plans (spec 9.1); the phone does not author them, so
            // there is nothing here to export.
        )
    }
}

/** Fallback name for a rule that carries none, so a warning can still point at it. */
private fun app.phantom.config.route.RuleSpec.label(): String =
    name.ifEmpty { listOf(domain, domainSuffix, ipCidr, ruleSet, packageName).flatten().firstOrNull() ?: "без имени" }

private fun IdentityField.toBundleField(): BundleIdentityField = BundleIdentityField(
    mode = when (mode) {
        FieldMode.INHERIT -> BundleFieldMode.INHERIT
        FieldMode.OMIT -> BundleFieldMode.OMIT
        FieldMode.CUSTOM -> BundleFieldMode.CUSTOM
    },
    value = value,
)
