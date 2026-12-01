#include "include/testing/pipeline/stages/ChainPingStage.h"

#include "include/configs/outbounds/chain.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/Group.h"
#include "include/global/Configs.hpp"
#include "include/ui/mainWindow/TestRunner.h"

#include <QMutex>
#include <QMutexLocker>
#include <QSemaphore>
#include <QSet>
#include <QThread>

#include <memory>

namespace Configs {
    namespace {
        // Builds "candidate reached through reference" as a real chain profile.
        //
        // Hop order is the subtle part, and it was the wrong way round here
        // until 2026-09-03. `Configs::chain` says "from in to out" and means it:
        // list[0] is the hop this PC dials, list[last] is the server that talks
        // to the destination. Two things settle it. The build reverses the list
        // (generate.cpp: entIDs = landing_proxy + reversed hops + front_proxy)
        // and links ents[i].detour = ents[i+1], and `detour` in sing-box means
        // "connect through", so the last entry - the one with no detour - is the
        // one dialed from this machine; that entry is list[0]. And a profile
        // using an extra core, whose socks server is a local 127.0.0.1 process
        // that can only be dialed directly, is required to sit exactly there.
        //
        // So the reference, which is the hop we trust to be reachable, goes
        // first, and the candidate is the exit being judged. The old order
        // probed the reference through each candidate - a candidate that just
        // failed a direct ping cannot carry that, so the stage condemned
        // exactly the servers it exists to rescue, and the chain profiles it
        // filed under "via reference" all exited at the reference.
        std::shared_ptr<Profile> makeChainProfile(int candidateID, int referenceID, const QString& candidateName) {
            auto profile = dataManager->profilesRepo->NewProfile("chain");
            if (profile == nullptr || profile->outbound == nullptr) return nullptr;
            auto chainOutbound = profile->Chain();
            if (chainOutbound == nullptr) return nullptr;

            chainOutbound->list = {referenceID, candidateID};
            chainOutbound->name = QObject::tr("%1 (via reference)").arg(candidateName);
            return profile;
        }
    } // namespace

    QString ChainPingStage::displayName() const {
        return QObject::tr("Chained retry");
    }

    StageResult ChainPingStage::run(const StageContext& ctx, const QList<int>& candidates) {
        StageResult result;
        if (candidates.isEmpty()) return result;

        const int referenceID = ctx.referenceProfileID;
        if (referenceID < 0 || ctx.testRunner == nullptr || ctx.group == nullptr) {
            // Without a reference there is nothing to route through, so every
            // candidate simply stays rejected by the previous stage's verdict.
            result.note = QObject::tr("no reference server is set for this group, so there was nothing "
                                      "to route through");
            if (ctx.log) ctx.log(QObject::tr("Chained retry skipped: %1.").arg(result.note));
            result.keep = candidates;
            for (const int candidateID : candidates) result.undecided.insert(candidateID);
            return result;
        }

        const int chainGroupID = ctx.chainGroupID;
        if (chainGroupID < 0) {
            result.note = QObject::tr("no group is set to hold the chains this stage builds");
            if (ctx.log) ctx.log(QObject::tr("Chained retry skipped: %1.").arg(result.note));
            result.keep = candidates;
            for (const int candidateID : candidates) result.undecided.insert(candidateID);
            return result;
        }

        // Reuse the helper for the same candidate/reference pair. Pipeline runs
        // are non-destructive, so creating a fresh helper every time would both
        // duplicate rows and make a stale latency look like a fresh measurement.
        QHash<int, int> existingChains;
        if (const auto chainGroup = dataManager->groupsRepo->GetGroup(chainGroupID)) {
            const auto helpers = dataManager->profilesRepo->GetProfileBatch(chainGroup->Profiles());
            for (const auto& helper : helpers) {
                if (helper == nullptr || helper->type != QStringLiteral("chain")) continue;
                const auto chain = helper->Chain();
                if (chain == nullptr || chain->list.size() != 2 || chain->list[0] != referenceID) continue;
                existingChains.insert(chain->list[1], helper->id);
            }
        }

        // A chain profile per candidate, all probed in one sweep. Building them
        // up front costs nothing: the survivors are the artefact this stage is
        // meant to produce, and the failures are cheap to drop.
        QList<int> chainIDs;
        QHash<int, int> chainToCandidate;
        QSet<int> visited;
        for (const int candidateID : candidates) {
            while (ctx.pauseRequested && ctx.pauseRequested() && (!ctx.stopRequested || !ctx.stopRequested())) {
                QThread::msleep(100);
            }
            if (ctx.stopRequested && ctx.stopRequested()) break;
            visited.insert(candidateID);
            const auto candidate = dataManager->profilesRepo->GetProfile(candidateID);
            if (candidate == nullptr || candidate->outbound == nullptr) {
                result.undecided.insert(candidateID);
                continue;
            }
            // A chain cannot be a hop in another chain, so an already-chained
            // profile has nothing to gain here.
            if (candidate->type == "chain") {
                result.undecided.insert(candidateID);
                continue;
            }

            const int existingID = existingChains.value(candidateID, -1);
            if (existingID >= 0) {
                chainIDs.append(existingID);
                chainToCandidate.insert(existingID, candidateID);
                continue;
            }

            auto chainProfile = makeChainProfile(candidateID, referenceID, candidate->outbound->name);
            if (chainProfile == nullptr || !dataManager->profilesRepo->AddProfile(chainProfile, chainGroupID)) {
                result.undecided.insert(candidateID);
                continue;
            }

            chainIDs.append(chainProfile->id);
            chainToCandidate.insert(chainProfile->id, candidateID);
        }

        for (const int candidateID : candidates) {
            if (!visited.contains(candidateID)) result.undecided.insert(candidateID);
        }

        if (chainIDs.isEmpty()) {
            result.keep = candidates;
            for (const int candidateID : candidates) result.undecided.insert(candidateID);
            return result;
        }

        auto reportedMutex = std::make_shared<QMutex>();
        auto reported = std::make_shared<QSet<int>>();
        QSemaphore finished;
        const auto onItemVerdict = ctx.onItemVerdict;
        ctx.testRunner->runUrlTests(
            chainIDs, [&finished] { finished.release(); },
            [reportedMutex, reported, chainToCandidate, onItemVerdict](const int chainID) {
                {
                    QMutexLocker lock(reportedMutex.get());
                    reported->insert(chainID);
                }
                if (onItemVerdict) {
                    const int candidateID = chainToCandidate.value(chainID, -1);
                    if (candidateID >= 0) {
                        const auto chainProfile = dataManager->profilesRepo->GetProfile(chainID);
                        const bool answered = chainProfile != nullptr && chainProfile->latency > 0;
                        onItemVerdict(candidateID, answered,
                                      answered ? QString()
                                               : QObject::tr("no response through the reference server"));
                    }
                }
            });
        finished.acquire();
        QSet<int> reportedSnapshot;
        {
            QMutexLocker lock(reportedMutex.get());
            reportedSnapshot = *reported;
        }

        QList<int> rescued;
        for (const int chainID : chainIDs) {
            const int candidateID = chainToCandidate.value(chainID, -1);
            if (candidateID < 0) continue;
            const bool wasReported = reportedSnapshot.contains(chainID);
            if (!wasReported) {
                result.undecided.insert(candidateID);
                continue;
            }

            result.chainOf.insert(candidateID, chainID);
            const auto chainProfile = dataManager->profilesRepo->GetProfile(chainID);
            const bool answered = chainProfile != nullptr && chainProfile->latency > 0;
            if (!answered) {
                result.reasons.insert(candidateID, QObject::tr("no response through the reference server"));
                continue; // a fresh failure; the original is kept and marked failed
            }

            rescued.append(candidateID);
            result.Relocate(candidateID,
                            QObject::tr("reachable only through the reference server; a chain was created"));
        }

        const QSet<int> rescuedSet(rescued.begin(), rescued.end());
        for (const int candidateID : candidates) {
            if (!rescuedSet.contains(candidateID)) result.keep.append(candidateID);
        }
        return result;
    }
} // namespace Configs
