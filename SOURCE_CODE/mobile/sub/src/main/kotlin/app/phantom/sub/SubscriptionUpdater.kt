package app.phantom.sub

import app.phantom.config.parse.LinkParser
import app.phantom.config.parse.ParseBodyException
import app.phantom.config.parse.ParseResult
import app.phantom.data.entity.SubscriptionEntity
import app.phantom.data.repo.IdentityRepo
import app.phantom.data.repo.ServerRepo
import app.phantom.data.repo.SubscriptionRepo
import app.phantom.sub.fetch.FetchResult
import app.phantom.sub.fetch.SubscriptionFetcher
import app.phantom.sub.identity.DeviceDefaults
import app.phantom.sub.identity.IdentityResolver
import app.phantom.sub.merge.MergeResult
import app.phantom.sub.merge.SubscriptionMerger

/** Maximum number of unparsed links kept on the subscription for display (spec 5.2 step 3). */
private const val MAX_UNPARSED_SAMPLE = 20

/** Written to `lastUpdateError` when a body parses (isn't HTML) but not one link in it is valid —
 * e.g. a JSON core config instead of a link list. That's not a subscription with zero servers,
 * it's a format PHANTOM can't read. */
private const val UNSUPPORTED_FORMAT_MESSAGE = "формат не поддержан"

/** Thrown (wrapped in [Result.failure]) when a subscription update doesn't produce a merge. */
class SubscriptionUpdateException(message: String) : Exception(message)

/**
 * Runs one subscription update end to end (spec 5.2): resolve its identity, fetch, parse, merge
 * by identityKey, and persist. On [FetchResult.Error], an unparsable body, or a body where
 * nothing at all parsed, existing servers are left alone and the subscription's `lastUpdateError`
 * is written instead.
 */
class SubscriptionUpdater(
    private val subscriptionRepo: SubscriptionRepo,
    private val serverRepo: ServerRepo,
    private val identityRepo: IdentityRepo,
    private val fetcher: SubscriptionFetcher,
    private val device: DeviceDefaults,
) {
    suspend fun update(subscriptionId: Long): Result<MergeResult> {
        val subscription = subscriptionRepo.getById(subscriptionId)
            ?: return Result.failure(NoSuchElementException("subscription $subscriptionId not found"))

        val identity = subscription.identityId?.let { identityRepo.getById(it) }
        val resolved = IdentityResolver.resolve(identity, device)

        return when (val fetched = fetcher.fetch(subscription.url, resolved)) {
            is FetchResult.Error -> {
                subscriptionRepo.update(subscription.copy(lastUpdateError = fetched.message))
                Result.failure(SubscriptionUpdateException(fetched.message))
            }
            is FetchResult.Ok -> applyFetched(subscription, fetched)
        }
    }

    private suspend fun applyFetched(subscription: SubscriptionEntity, fetched: FetchResult.Ok): Result<MergeResult> {
        val parsed = try {
            LinkParser.parseBody(fetched.body)
        } catch (e: ParseBodyException) {
            val message = "unsupported subscription format"
            subscriptionRepo.update(subscription.copy(lastUpdateError = message))
            return Result.failure(SubscriptionUpdateException(message))
        }

        if (parsed.isNotEmpty() && parsed.none { it is ParseResult.Ok }) {
            // Not "a subscription with zero servers" — a body that isn't a link list at all.
            // Keep the unparsed count/sample so the UI can still show what went wrong, but don't
            // touch existing servers and don't report success.
            val unparsed = parsed.filterIsInstance<ParseResult.Failed>().map { it.link }
            subscriptionRepo.update(
                subscription.copy(
                    lastUpdateError = UNSUPPORTED_FORMAT_MESSAGE,
                    unparsedCount = unparsed.size,
                    unparsedSample = unparsed.take(MAX_UNPARSED_SAMPLE),
                ),
            )
            return Result.failure(SubscriptionUpdateException(UNSUPPORTED_FORMAT_MESSAGE))
        }

        val existing = serverRepo.getForSubscription(subscription.id)
        val (merged, mergeResult) = SubscriptionMerger.merge(existing, parsed, subscription.id)

        serverRepo.applyMerge(merged, mergeResult.removedIds)

        subscriptionRepo.update(
            subscription.copy(
                lastUpdateAt = System.currentTimeMillis(),
                lastUpdateError = null,
                unparsedCount = mergeResult.unparsed.size,
                unparsedSample = mergeResult.unparsed.take(MAX_UNPARSED_SAMPLE),
                upload = fetched.userInfo?.upload ?: subscription.upload,
                download = fetched.userInfo?.download ?: subscription.download,
                total = fetched.userInfo?.total ?: subscription.total,
                expire = fetched.userInfo?.expire ?: subscription.expire,
            ),
        )

        return Result.success(mergeResult)
    }
}
