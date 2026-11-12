#include "include/configs/pool/PoolUpdater.h"

#include "include/configs/pool/RepoScanner.h"
#include "include/configs/pool/SourceUrl.h"
#include "include/configs/sub/GroupUpdater.hpp"
#include "include/database/BlacklistRepo.h"
#include "include/database/GroupsRepo.h"
#include "include/database/PoolSourcesRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SubIdentitiesRepo.h"
#include "include/database/entities/Group.h"
#include "include/database/entities/PoolSource.h"
#include "include/database/entities/Profile.h"
#include "include/global/Configs.hpp"
#include "include/global/HTTPRequestHelper.hpp"

#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QThread>

namespace Configs {
    namespace {
        // Consecutive failures that mean the network went away rather than that
        // one address is bad.
        constexpr int kFailuresBeforeGivingUp = 10;

        // How often a long source reports where it has got to.
        constexpr int kProgressEvery = 20;

        // The pool's notion of "the same server": the whole share link with the
        // display name stripped, which is what "Remove duplicates" already
        // compares. Computed here rather than borrowed from ProfileFilter's
        // helper because that helper is private to its translation unit, and
        // exporting it would mean editing an upstream header for one line.
        QString linkKey(const std::shared_ptr<Profile>& profile) {
            if (profile == nullptr || profile->outbound == nullptr) return {};
            return profile->outbound->ExportJsonLink(true);
        }

        std::shared_ptr<Group> ensurePoolGroup() {
            const int stored = dataManager->settingsRepo->pool_group_id;
            if (stored >= 0) {
                if (auto existing = dataManager->groupsRepo->GetGroup(stored); existing != nullptr) return existing;
            }

            auto created = GroupsRepo::NewGroup();
            created->name = QObject::tr("PHANTOM · pool");
            // The pool has no URL of its own; its contents come from the
            // sources, so the subscription auto-refresh has nothing to do here.
            created->skip_auto_update = true;
            if (!dataManager->groupsRepo->AddGroup(created)) return nullptr;

            dataManager->settingsRepo->pool_group_id = created->id;
            dataManager->settingsRepo->Save();
            return created;
        }

        // What to call a source in the log and the report. An unnamed list
        // source must not fall back to its payload the way a single URL can:
        // that payload is forty lines long. A repository, on the other hand,
        // is best named by its payload - the discovered addresses are raw file
        // URLs, and the project link is what the user typed.
        QString describeSource(const PoolSource& source, const QStringList& urls) {
            if (!source.name.isEmpty()) return source.name;
            return FormatDefaultSourceName(source);
        }

        // The addresses a source will fetch this run. Identical to
        // PoolSource::Urls() for everything but a repository, whose list is
        // discovered here because discovering it is a network call the entity
        // must not make.
        QStringList resolveUrls(const PoolSource& source,
                                const std::function<void(const QString&)>& log,
                                QString& error) {
            if (source.kind != SourceKind::Repository) return source.Urls();

            auto scan = RepoScanner::Discover(source.payload, log);
            error = scan.error;
            if (!scan.warning.isEmpty() && log) {
                log(QObject::tr("  note: %1").arg(scan.warning));
            }
            return scan.urls;
        }

        // Downloads one address of a source, after rewriting it to the address
        // that actually serves the file, and falling back to a CDN copy when the
        // host turns us away for asking too often rather than because the file is
        // gone. A source of forty GitHub addresses hits that limit on its first
        // refresh, and reporting forty dead addresses would be a lie about what
        // happened.
        //
        // `preferMirror` is remembered across the addresses of one source: a
        // rate limit is per IP, not per file, so once the mirror has rescued one
        // address it will be needed for the rest too. Asking the host first each
        // time would spend a doomed request per file to re-learn that - on a
        // hundred-file repository, minutes of nothing.
        bool readUrl(const PoolSource& source, const QString& url, QString& content, QString& error,
                     bool& preferMirror, const std::function<void(const QString&)>& log) {
            const auto identity = dataManager->subIdentitiesRepo->GetIdentity(source.identity_id);
            const bool sendHwid = dataManager->settingsRepo->sub_send_hwid;

            // A forge's web address answers with a page, not the file, and the
            // parser finds no servers in a page - so the source reads as empty
            // with no error anywhere. Only that case is logged: it is the one
            // the user has to go and fix. The other rewrite this does - a raw
            // address that merely redirects - changes nothing they would care
            // about and would only fill the log.
            QString fetch = url;
            bool wasPage = false;
            if (const QString raw = SourceUrl::RawFile(url, &wasPage); !raw.isEmpty()) {
                fetch = raw;
                if (wasPage && log) {
                    log(QObject::tr("  %1 is a page, not a file — reading %2").arg(url, raw));
                }
            }

            const QString mirror = SourceUrl::Mirror(fetch);

            if (preferMirror && !mirror.isEmpty()) {
                auto viaMirror = NetworkRequestHelper::HttpGet(mirror, sendHwid, false, identity.get());
                if (viaMirror.error.isEmpty()) {
                    content = viaMirror.data;
                    return true;
                }
                // The mirror has stopped working, so the assumption behind
                // skipping the host no longer holds. Give the host its turn back.
                preferMirror = false;
            }

            auto resp = NetworkRequestHelper::HttpGet(fetch, sendHwid, false, identity.get());
            if (resp.error.isEmpty()) {
                content = resp.data;
                return true;
            }

            // Anything but a 404 is worth one attempt at the mirror. Keying on
            // 429 alone was not enough: a throttled reply that Qt also aborts
            // arrives with no status attribute at all, so the retry never fired
            // for it even though the error text said 429. A 404 is the one
            // answer the mirror cannot improve on - the file is not there.
            if (resp.status != 404) {
                if (!mirror.isEmpty()) {
                    auto retry = NetworkRequestHelper::HttpGet(mirror, sendHwid, false, identity.get());
                    if (retry.error.isEmpty()) {
                        if (log) {
                            log(QObject::tr("  %1 did not answer (%2), read from the CDN mirror instead")
                                    .arg(fetch, resp.status > 0 ? QString::number(resp.status)
                                                                : QObject::tr("no status")));
                        }
                        preferMirror = true;
                        content = retry.data;
                        return true;
                    }
                    // Both refused, and the difference matters: a rate limit
                    // that the mirror also fails to dodge is a different problem
                    // from a bad address, and reporting only the first attempt
                    // hides that a second one was even made.
                    error = QObject::tr("%1 — and the CDN mirror failed too: %2")
                                .arg(resp.error, retry.error);
                    return false;
                }
            }

            error = resp.error;
            return false;
        }
    } // namespace

    void PoolUpdater::RefreshSourceStats() {
        const int poolID = dataManager->settingsRepo->pool_group_id;
        if (poolID < 0) return;
        const auto pool = dataManager->groupsRepo->GetGroup(poolID);
        if (pool == nullptr) return;

        const auto listed = dataManager->poolSourcesRepo->ListedCounts();
        QHash<int, int> alive;
        QHash<int, int> uniqueAlive;
        dataManager->poolSourcesRepo->AliveCounts(pool->alive_group_id, alive, uniqueAlive);

        const qint64 now = QDateTime::currentSecsSinceEpoch();
        for (const int sourceID : dataManager->poolSourcesRepo->GetAllSourceIds()) {
            auto source = dataManager->poolSourcesRepo->GetSource(sourceID);
            if (source == nullptr) continue;
            source->listed_count = listed.value(sourceID, 0);
            source->alive_count = alive.value(sourceID, 0);
            source->unique_alive_count = uniqueAlive.value(sourceID, 0);
            source->stats_at = now;

            // v2: backfill empty names with a meaningful default on the first
            // run after adding them.
            if (source->name.isEmpty()) {
                source->name = FormatDefaultSourceName(*source);
            }

            dataManager->poolSourcesRepo->Save(source);
        }
    }

    PoolReport PoolUpdater::Run(const std::function<void(const QString&)>& log,
                                const std::function<bool()>& stopRequested,
                                const std::function<bool()>& pauseRequested) {
        PoolReport report;

        auto pool = ensurePoolGroup();
        if (pool == nullptr) {
            report.aborted = true;
            report.abortReason = QObject::tr("the pool group could not be created");
            return report;
        }
        report.poolGroupID = pool->id;

        const auto sourceIDs = dataManager->poolSourcesRepo->GetAllSourceIds();
        if (sourceIDs.isEmpty()) {
            report.aborted = true;
            report.abortReason = QObject::tr("no sources are configured");
            return report;
        }

        // --- phase 1: fetch and parse everything ---------------------------
        //
        // Nothing is written to the pool yet. A source that fails here simply
        // does not vote in phase 2, which is what keeps a network blip from
        // being mistaken for "the subscription dropped every server".
        QHash<QString, std::shared_ptr<Profile>> incoming;  // link key -> parsed profile
        QHash<QString, int> claimedBy;                      // link key -> source that first listed it

        // Sources allowed to retire servers in phase 2: those that read every
        // address they list. Deliberately narrower than "read something", which
        // is tracked apart - a list source that lost one address of forty still
        // contributes, it just does not get to declare anything gone.
        QSet<int> authoritative;
        bool readAnything = false;

        // What each source listed this run, for the per-source figures. Held as
        // link keys because that is what phase 1 has; phase 2 turns them into
        // profile ids once every server has one. The strings are shared with
        // `incoming` rather than copied - Qt refcounts them - so this costs a
        // hash node per listing, not a second copy of every share link.
        QHash<int, QSet<QString>> listedBySource;

        for (const int sourceID : sourceIDs) {
                        while (pauseRequested && pauseRequested() && !(stopRequested && stopRequested())) {
                QThread::msleep(100);
            }
            if (stopRequested && stopRequested()) {
                report.aborted = true;
                report.abortReason = QObject::tr("cancelled");
                return report;
            }

            auto source = dataManager->poolSourcesRepo->GetSource(sourceID);
            if (source == nullptr || !source->enabled) continue;

            PoolSourceOutcome outcome;
            outcome.sourceID = sourceID;
            // Named before the addresses are known, which costs nothing: a
            // repository is named by its payload and everything else by the
            // addresses it already carries.
            outcome.name = describeSource(*source, source->Urls());

            if (log) log(QObject::tr("Reading \"%1\"...").arg(outcome.name));

            // A repository is scanned first: its addresses are what the project
            // holds right now, not what it held when the source was created.
            const auto urls = resolveUrls(*source, log, outcome.error);
            outcome.urlsTotal = static_cast<int>(urls.size());

            // Servers this source listed, across all of its addresses. Kept per
            // source rather than per address because the same server appearing
            // in two files of one repository is one server, not two.
            QSet<QString> ownKeys;

            // The parser handles every format a subscription may arrive in -
            // base64, Clash YAML, sing-box JSON, bare links - and leaves the
            // result in memory. Nothing is persisted until phase 2 decides to.
            auto absorb = [&](const QString& content) {
                Subscription::RawUpdater parser;
                parser.gid_add_to = -1;
                parser.silent = true;
                parser.update(content);
                for (const auto& parsed : parser.updated_order) {
                    const auto key = linkKey(parsed);
                    if (key.isEmpty() || ownKeys.contains(key)) continue;
                    ownKeys.insert(key);
                    if (!incoming.contains(key)) {
                        incoming.insert(key, parsed);
                        claimedBy.insert(key, sourceID);
                    }
                }
            };

            bool everyUrlRead = true;
            if (source->kind == SourceKind::Raw) {
                // Nothing to fetch: the payload is the content. A raw source is
                // therefore always authoritative, which is right - only the user
                // ever changes it.
                absorb(source->payload);
                readAnything = true;
            } else {
                int consecutiveFailures = 0;
                int done = 0;
                // Per source, not per run: two sources can sit on different
                // hosts, and one being throttled says nothing about the other.
                bool preferMirror = false;
                for (const auto& url : urls) {
                    while (pauseRequested && pauseRequested() && !(stopRequested && stopRequested())) {
                        QThread::msleep(100);
                    }
                    if (stopRequested && stopRequested()) {
                        report.aborted = true;
                        report.abortReason = QObject::tr("cancelled");
                        return report;
                    }

                    QString content;
                    QString error;
                    if (!readUrl(*source, url, content, error, preferMirror, log)) {
                        everyUrlRead = false;
                        if (outcome.error.isEmpty()) outcome.error = error;
                        if (log) log(QObject::tr("  %1 failed: %2").arg(url, error));

                        // A source of a hundred addresses, each waiting out its
                        // own ten-second timeout, is a quarter of an hour of a
                        // frozen refresh once the network drops. Enough failures
                        // in a row is that, not bad luck, so the rest is left for
                        // the next run - which keeps this source non-authoritative
                        // and therefore unable to retire anything.
                        if (++consecutiveFailures >= kFailuresBeforeGivingUp) {
                            if (log) {
                                log(QObject::tr("  giving up on \"%1\" after %2 failures in a row; "
                                                "%3 of %4 addresses were read")
                                        .arg(outcome.name)
                                        .arg(consecutiveFailures)
                                        .arg(outcome.urlsOk)
                                        .arg(urls.size()));
                            }
                            break;
                        }
                        continue;
                    }
                    consecutiveFailures = 0;
                    ++outcome.urlsOk;
                    readAnything = true;
                    absorb(content);

                    // A hundred sequential fetches is a minute of silence
                    // otherwise, which reads as a hang.
                    if (++done % kProgressEvery == 0 && urls.size() > kProgressEvery && log) {
                        log(QObject::tr("  %1 of %2 addresses, %3 servers so far...")
                                .arg(done)
                                .arg(urls.size())
                                .arg(ownKeys.size()));
                    }
                }
                if (urls.isEmpty()) {
                    everyUrlRead = false;
                    if (outcome.error.isEmpty()) {
                        outcome.error = QObject::tr("no address is configured");
                    }
                }
            }

            outcome.parsed = static_cast<int>(ownKeys.size());
            listedBySource.insert(sourceID, ownKeys);
            // Authoritative only when nothing was missed. A list source with one
            // unreachable address out of forty still contributes its servers, but
            // it does not get to retire the ones it could not see this time -
            // that is the same reasoning that makes this whole pass two-phase.
            outcome.ok = everyUrlRead;
            report.sources.append(outcome);
            if (everyUrlRead) authoritative.insert(sourceID);

            source->last_updated = QDateTime::currentSecsSinceEpoch();
            source->last_count = outcome.parsed;
            source->last_error = outcome.error;
            dataManager->poolSourcesRepo->Save(source);

            if (outcome.urlsTotal > 1) {
                if (log) {
                    log(QObject::tr("\"%1\": %2 servers from %3 of %4 addresses.")
                            .arg(outcome.name)
                            .arg(outcome.parsed)
                            .arg(outcome.urlsOk)
                            .arg(outcome.urlsTotal));
                }
            } else if (log) {
                log(QObject::tr("\"%1\": %2 servers.").arg(outcome.name).arg(outcome.parsed));
            }
        }

        if (!readAnything) {
            report.aborted = true;
            report.abortReason = QObject::tr("every source failed, so the pool was left untouched");
            return report;
        }

        // Enforce the pool group's blacklist
        const auto blacklistKeys = dataManager->blacklistRepo->KeysFor(pool->id);
        if (!blacklistKeys.isEmpty()) {
            int blacklistedCount = 0;
            for (auto it = incoming.begin(); it != incoming.end(); ) {
                const auto identityKey = ProfileFilter::IdentityKey(it.value());
                if (blacklistKeys.contains(identityKey)) {
                    it = incoming.erase(it);
                    ++blacklistedCount;
                } else {
                    ++it;
                }
            }
            if (blacklistedCount > 0 && log) {
                log(QObject::tr("[pool] Skipped %1 blacklisted server(s).").arg(blacklistedCount));
            }
        }

        // --- phase 2: reconcile the pool -----------------------------------

        const auto owners = dataManager->poolSourcesRepo->Owners();
        const auto stamps = dataManager->poolSourcesRepo->QuarantineStamps();
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const qint64 sentence =
            static_cast<qint64>(qMax(0, dataManager->settingsRepo->pool_quarantine_hours)) * 3600;

        // Everything the pool already knows about, wherever a run has since
        // filed it. A server that passed the plan lives in the alive group and a
        // server reachable only through the reference lives in the chain group;
        // neither is in the pool any more, and treating "not in the pool" as
        // "new" is what used to re-add both on every refresh - re-testing them
        // from scratch and, for the chained ones, building a second chain beside
        // the first every single time.
        struct Tracked {
            int profileID = -1;
            bool removable = false; // the pool may retire it when its source drops it
        };
        QHash<QString, Tracked> tracked;

        const auto absorbGroup = [&](const int groupID, const bool removable) {
            if (groupID < 0) return;
            const auto group = dataManager->groupsRepo->GetGroup(groupID);
            if (group == nullptr) return;
            for (const auto& ent : dataManager->profilesRepo->GetProfileBatch(group->Profiles())) {
                if (ent == nullptr) continue;
                const auto key = linkKey(ent);
                if (!key.isEmpty()) tracked.insert(key, {ent->id, removable});
            }
        };

        absorbGroup(pool->id, true);
        absorbGroup(pool->alive_group_id, true);
        // Chains are left alone. The generated chain profile points at the
        // original by id, so retiring the original would leave the chain
        // dangling - and the chain group is small and hand-curated compared with
        // the pool, so nothing is gained by pruning it here.
        absorbGroup(pool->chain_group_id, false);

        QHash<QString, int> quarantined; // link key -> profile id serving a sentence
        if (const int quarantineID = pool->quarantine_group_id; quarantineID >= 0) {
            if (auto quarantineGroup = dataManager->groupsRepo->GetGroup(quarantineID); quarantineGroup != nullptr) {
                for (const auto& ent : dataManager->profilesRepo->GetProfileBatch(quarantineGroup->Profiles())) {
                    if (ent == nullptr) continue;
                    const auto key = linkKey(ent);
                    if (!key.isEmpty()) quarantined.insert(key, ent->id);
                }
            }
        }

        QList<std::shared_ptr<Profile>> toAdd;
        QList<int> toRelease;
        // Written in one go at the end: an owner row per server, on a refresh
        // that touches a hundred thousand of them, is a hundred thousand
        // transactions when written one at a time.
        QList<QPair<int, int>> ownerRows;
        // link key -> the profile now carrying it, for the per-source figures.
        QHash<QString, int> resolved;

        for (auto it = incoming.constBegin(); it != incoming.constEnd(); ++it) {
            const auto& key = it.key();

            if (const auto found = tracked.constFind(key); found != tracked.constEnd()) {
                ++report.kept;
                resolved.insert(key, found->profileID);
                // Re-stamp ownership: a source that has taken over a server
                // should be the one allowed to retire it later.
                ownerRows.append({found->profileID, claimedBy.value(key, -1)});
                continue;
            }

            if (const auto found = quarantined.constFind(key); found != quarantined.constEnd()) {
                resolved.insert(key, found.value());
                const qint64 since = stamps.value(found.value(), 0);
                // A stamp of 0 means the profile predates this bookkeeping;
                // treating it as "long ago" releases it once and then it is
                // stamped properly like everything else.
                if (since != 0 && now - since < sentence) {
                    ++report.held;
                    continue;
                }
                toRelease.append(found.value());
                ownerRows.append({found.value(), claimedBy.value(key, -1)});
                continue;
            }

            toAdd.append(it.value());
        }

        // Servers whose owner read every one of its addresses and still does not
        // list them. A server owned by a source that failed even partially - or
        // by a source the user deleted - is left alone: nobody authoritative
        // said it is gone.
        QList<int> toRemove;
        for (auto it = tracked.constBegin(); it != tracked.constEnd(); ++it) {
            if (!it->removable) continue;
            if (incoming.contains(it.key())) continue;
            const int owner = owners.value(it->profileID, -1);
            if (owner < 0 || !authoritative.contains(owner)) continue;
            toRemove.append(it->profileID);
        }

        if (!toRelease.isEmpty()) {
            auto quarantineGroup = dataManager->groupsRepo->GetGroup(pool->quarantine_group_id);
            auto released = dataManager->profilesRepo->GetProfileBatch(toRelease);
            QList<int> releasedIDs;
            releasedIDs.reserve(released.size());
            for (const auto& profile : released) {
                if (profile == nullptr) continue;
                profile->gid = pool->id;
                // The old verdict is what put it here; keeping it would let a
                // stale latency decide the next run before anything is measured.
                profile->ClearTestResults();
                releasedIDs.append(profile->id);
            }
            if (quarantineGroup != nullptr) quarantineGroup->RemoveProfileBatch(releasedIDs);
            pool->AddProfileBatch(releasedIDs);
            dataManager->profilesRepo->ClearTestMarkersBatch(releasedIDs);
            dataManager->profilesRepo->SaveBatchNow(released);
            dataManager->poolSourcesRepo->ClearQuarantineBatch(releasedIDs);
            if (quarantineGroup != nullptr) dataManager->groupsRepo->Save(quarantineGroup);
            report.released = static_cast<int>(releasedIDs.size());
        }

        if (!toAdd.isEmpty()) {
            if (!dataManager->profilesRepo->AddProfileBatch(toAdd, pool->id)) {
                if (log) log(QObject::tr("[pool] Failed to save new servers; they are not added to the pool."));
            } else {
                for (const auto& profile : toAdd) {
                    if (profile == nullptr || profile->id < 0) continue;
                    const auto key = linkKey(profile);
                    resolved.insert(key, profile->id);
                    ownerRows.append({profile->id, claimedBy.value(key, -1)});
                    ++report.added;
                }
            }
        }

        if (!toRemove.isEmpty()) {
            dataManager->profilesRepo->BatchDeleteProfiles(toRemove);
            report.removed = static_cast<int>(toRemove.size());
        }

        dataManager->poolSourcesRepo->SetOwnerBatch(ownerRows);
        dataManager->groupsRepo->Save(pool);

        // Record what each source lists, now that every key has a profile.
        // Only for sources that were read in full: one that half-answered keeps
        // the listing it had, for the same reason it keeps the right to retire
        // servers - the addresses it could not fetch are not evidence that it
        // stopped listing what was in them.
        for (auto it = listedBySource.constBegin(); it != listedBySource.constEnd(); ++it) {
            if (!authoritative.contains(it.key())) continue;
            QList<int> profileIDs;
            profileIDs.reserve(it.value().size());
            for (const auto& key : it.value()) {
                const int profileID = resolved.value(key, -1);
                if (profileID >= 0) profileIDs.append(profileID);
            }
            dataManager->poolSourcesRepo->ReplaceListings(it.key(), profileIDs);
        }
        dataManager->poolSourcesRepo->ForgetListingsOfMissingSources(sourceIDs);

        RefreshSourceStats();

        if (log) {
            log(QObject::tr("Pool: %1 added, %2 kept, %3 released, %4 held, %5 removed.")
                    .arg(report.added)
                    .arg(report.kept)
                    .arg(report.released)
                    .arg(report.held)
                    .arg(report.removed));
        }
        return report;
    }
} // namespace Configs
