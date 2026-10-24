#include "include/testing/pipeline/PipelineRunner.h"

#include "include/database/BlacklistRepo.h"
#include "include/database/GroupRoles.h"
#include "include/database/GroupsRepo.h"
#include "include/database/PoolSourcesRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/entities/Group.h"
#include "include/database/entities/PipelinePlan.h"
#include "include/global/Configs.hpp"
#include "include/global/Utils.hpp"
#include "include/ui/mainWindow/TestRunner.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QMutexLocker>
#include <QSemaphore>
#include <QSet>
#include <QThread>

#include <atomic>
#include <memory>
#include <utility>
#include <vector>

namespace Configs {
    namespace {
        // Files profiles into another group. The batching this needs at pool
        // size - and the "already there" case, which is what filing survivors
        // asks for when the run is on the group they belong in - both live in
        // the repository, so this is only the run's own guard rail.
        void moveProfiles(const std::shared_ptr<Group>& from, int toGroupID, const QList<int>& profileIDs) {
            if (profileIDs.isEmpty() || toGroupID < 0 || from == nullptr) return;
            dataManager->profilesRepo->MoveProfilesToGroup(profileIDs, toGroupID);
        }

        // A clean sweep with nothing to vouch for the connection is not a verdict,
        // it is a symptom - see the long note at the end of Run(). Ten is the
        // smallest group the argument holds for.
        constexpr int kCleanSweepFloor = 10;

        // v2: reject timing "as soon as known".
        //
        // Collects the verdicts a stage reports while it is still running and hands
        // them on in batches - fifty of them, or every half second, whichever comes
        // first. Batching is not a nicety here: filing is a move or a delete over
        // the profile table, and on a pool of a hundred and fifty thousand a
        // statement per server is the difference between a second and a quarter of
        // an hour (guide §16).
        //
        // It drains on a thread of its own rather than on whichever test thread
        // reported the verdict: those threads are the ones measuring, and a
        // database write in the middle of a measurement is a measurement of the
        // database. Finish() stops it and flushes what is left, so by the time the
        // runner looks at the report again nothing else is touching it.
        class ImmediateFiler {
        public:
            using Flush = std::function<void(const QList<int>&, const QHash<int, QString>&)>;

            explicit ImmediateFiler(Flush flush) : flush_(std::move(flush)) {
                // Started here so the first flush waits the full interval like
                // every later one, instead of firing at the first 50 ms tick.
                sinceFlush_.start();
                runOnNewThread([this] {
                    while (!stop_.load()) {
                        QThread::msleep(kTickMs);
                        drain(false);
                    }
                    exited_.release();
                });
            }

            ImmediateFiler(const ImmediateFiler&) = delete;
            ImmediateFiler& operator=(const ImmediateFiler&) = delete;

            ~ImmediateFiler() { Finish(); }

            void Add(const int profileID, const QString& reason) {
                // A verdict arriving after the stage is over is one the runner will
                // file itself at the boundary; queueing it here would be queueing it
                // for a thread that has already gone.
                if (finished_.load()) return;
                QMutexLocker lock(&mu_);
                if (queuedIDs_.contains(profileID)) return;
                queuedIDs_.insert(profileID);
                pending_.append(profileID);
                reasons_.insert(profileID, reason);
            }

            // Stops the thread and files whatever is still queued, on the caller's
            // thread. Idempotent, so the destructor can call it too.
            void Finish() {
                if (finished_.exchange(true)) return;
                stop_.store(true);
                exited_.acquire();
                drain(true);
            }

        private:
            static constexpr int kTickMs = 50;
            static constexpr int kFlushIntervalMs = 500;
            static constexpr int kFlushSize = 50;

            void drain(const bool force) {
                QList<int> batch;
                QHash<int, QString> reasons;
                {
                    QMutexLocker lock(&mu_);
                    if (pending_.isEmpty()) return;
                    if (!force && pending_.size() < kFlushSize &&
                        sinceFlush_.isValid() && sinceFlush_.elapsed() < kFlushIntervalMs) {
                        return;
                    }
                    batch = std::move(pending_);
                    pending_.clear();
                    for (const int id : batch) reasons.insert(id, reasons_.value(id));
                    sinceFlush_.restart();
                }
                // Outside the lock: the flush writes to the database, and a
                // reporting thread must not be held up behind it.
                if (flush_) flush_(batch, reasons);
            }

            Flush flush_;
            QMutex mu_;
            QList<int> pending_;
            QSet<int> queuedIDs_;
            QHash<int, QString> reasons_;
            QElapsedTimer sinceFlush_;
            std::atomic<bool> stop_{false};
            QSemaphore exited_;
            std::atomic<bool> finished_{false};
        };
    } // namespace

    int PipelineRunner::RejectFiler::FiledCount() const {
        QMutexLocker lock(&mu_);
        return static_cast<int>(filedOrder_.size());
    }

    QList<int> PipelineRunner::RejectFiler::Filed() const {
        QMutexLocker lock(&mu_);
        return filedOrder_;
    }

    int PipelineRunner::RejectFiler::File(const QList<int>& profileIDs, const QHash<int, QString>& reasons) {
        QMutexLocker lock(&mu_);
        QList<int> fresh;
        fresh.reserve(profileIDs.size());
        for (const int profileID : profileIDs) {
            if (filed_.contains(profileID)) continue;
            filed_.insert(profileID);
            fresh.append(profileID);
        }
        if (fresh.isEmpty()) return 0;

        // The ban goes first, while the profiles still exist: it is built from the
        // server's identity, and a deleted row has no identity left to read.
        QString blacklistNote;
        if (plan_->blacklist_rejected && owner_ != nullptr) {
            const bool isPool = owner_->id == dataManager->settingsRepo->pool_group_id;
            if (!isPool && owner_->url.isEmpty()) {
                if (!saidPoolHasNoSubscription_) {
                    saidPoolHasNoSubscription_ = true;
                    if (log_) {
                        log_(QObject::tr("blacklist skipped: \"%1\" is not a subscription")
                                 .arg(owner_->name));
                    }
                }
            } else {
                const auto profiles = dataManager->profilesRepo->GetProfileBatch(fresh);
                const auto source = QStringLiteral("pipeline:%1").arg(plan_->name);
                // Each row carries the profile's own rejection reason (design 3.4);
                // the batch verdict is only the fallback for a profile whose stage
                // gave none.
                const int added = dataManager->blacklistRepo->AddBatch(
                    owner_->id, profiles, reasons, QObject::tr("rejected by the test plan"), source);
                if (added > 0 && log_) {
                    log_(QObject::tr("Blacklisted %1 rejected server(s) in \"%2\".")
                             .arg(added)
                             .arg(owner_->name));
                }
                blacklistNote = QObject::tr("blacklisted");
            }
        }

        QString where;
        if (plan_->delete_rejected) {
            QList<int> doomed = fresh;
            if (log_) log_(QObject::tr("Deleting %1 rejected profiles.").arg(doomed.size()));
            dataManager->profilesRepo->BatchDeleteProfiles(doomed);
            where = QObject::tr("deleted");
        } else {
            const int quarantineID =
                runner_.ensureGroup(owner_, &Group::quarantine_group_id, QObject::tr("quarantine"));
            if (quarantineID < 0) {
                // Nowhere to put them, so they are still in the source group.
                // Stamping them anyway would have the pool refuse to re-admit
                // servers that were never actually quarantined - and they must not
                // be remembered as filed either, or the final pass would skip them.
                if (log_) log_(QObject::tr("Could not create the quarantine group; nothing was moved."));
                for (const int profileID : fresh) filed_.remove(profileID);
                return 0;
            }
            moveProfiles(group_, quarantineID, fresh);
            // Stamp when each was rejected. The pool reads this to decide whether
            // a source may bring the server back yet; without the stamp every
            // refresh would re-admit the whole graveyard and re-test it.
            dataManager->poolSourcesRepo->MarkQuarantinedBatch(fresh, QDateTime::currentSecsSinceEpoch());
            if (log_) log_(QObject::tr("Moved %1 rejected profiles to quarantine.").arg(fresh.size()));
            where = QObject::tr("quarantine");
        }

        if (!blacklistNote.isEmpty()) where += QStringLiteral(" · ") + blacklistNote;
        for (const int profileID : fresh) {
            filedOrder_.append(profileID);
            report_.destinations.insert(profileID, where);
            // Carried over so a caller that files in batches still ends with one
            // reason per profile in the report.
            if (reasons.contains(profileID) && !report_.reasons.contains(profileID)) {
                report_.reasons.insert(profileID, reasons.value(profileID));
            }
        }
        return static_cast<int>(fresh.size());
    }

    bool PipelineRunner::referenceIsAlive(const std::shared_ptr<Group>& group, QString& reason) {
        const int referenceID = group->reference_profile_id;
        // No reference is not a failure: it only means the chained retry has
        // nothing to route through, and that stage says so for itself.
        if (referenceID < 0) return true;

        const auto reference = dataManager->profilesRepo->GetProfile(referenceID);
        if (reference == nullptr) {
            // Most often a subscription update that re-created the server under
            // a new id before the updater learned to follow it. Said with the
            // way out, because the fix is in the group, not in the servers.
            reason = QObject::tr("the reference server (id %1) no longer exists - it was deleted, most "
                                 "likely by a subscription update. Pick a new one: select a server "
                                 "and use \"Set as subscription reference\".")
                         .arg(referenceID);
            return false;
        }

        QSemaphore finished;
        testRunner_->runUrlTests({referenceID}, [&finished] { finished.release(); });
        finished.acquire();

        const auto refreshed = dataManager->profilesRepo->GetProfile(referenceID);
        if (refreshed != nullptr && refreshed->latency > 0) return true;

        // Everything downstream is measured against a working connection. If
        // the reference is down, the likeliest explanation is that the local
        // link is down - and running on would condemn the whole subscription
        // for it. Refusing to run is the safe answer.
        reason = QObject::tr("the reference server did not answer, so the connection itself is suspect");
        return false;
    }

    int PipelineRunner::ensureGroup(const std::shared_ptr<Group>& group, int Group::*field, const QString& suffix) {
        const int existing = group.get()->*field;
        if (existing >= 0 && dataManager->groupsRepo->GetGroup(existing) != nullptr) return existing;

        auto created = GroupsRepo::NewGroup();
        created->name = QStringLiteral("%1 · %2").arg(group->name, suffix);
        // Auxiliary groups are filled by the pipeline, not by a remote, so an
        // automatic subscription refresh has nothing to do with them.
        created->skip_auto_update = true;
        if (!dataManager->groupsRepo->AddGroup(created)) return -1;

        group.get()->*field = created->id;
        dataManager->groupsRepo->Save(group);
        return created->id;
    }

    std::shared_ptr<Group> PipelineRunner::filingOwner(const std::shared_ptr<Group>& group) const {
        if (group == nullptr) return nullptr;
        const auto relation = RelationOf(group->id);
        if (relation.parentID < 0) return group;
        auto parent = dataManager->groupsRepo->GetGroup(relation.parentID);
        return parent != nullptr ? parent : group;
    }

    void PipelineRunner::fileResults(const std::shared_ptr<Group>& group,
                                     const std::shared_ptr<Group>& owner,
                                     const std::shared_ptr<PipelinePlan>& plan,
                                     PipelineReport& report,
                                     RejectFiler& filer,
                                     const std::function<void(const QString&)>& log) {
        if (!report.relocated.isEmpty()) {
            moveProfiles(group, owner->chain_group_id, report.relocated);
        }

        // v2: through the filer, which skips whatever an earlier timing already
        // filed. With reject_timing "end" - the default - this is still the one and
        // only call, and it does exactly what the code here used to do inline.
        filer.File(report.rejected, report.reasons);

        if (report.survivors.isEmpty()) return;

        // Only the pool files its survivors somewhere else. A subscription's
        // group is the user's own list, and the code that refreshes it knows
        // nothing about auxiliary groups - a server moved out would simply be
        // downloaded back in on the next update, leaving one copy in each and a
        // fresh duplicate after every run. The pool is different: it is machine
        // -managed from end to end, and its refresh does know where its
        // survivors went.
        if (owner->id != dataManager->settingsRepo->pool_group_id) return;

        // Survivors leave the group they were tested in. That is what makes the
        // source group mean "not judged yet": whatever is left in the pool after
        // a run is exactly what arrived since the last one, so re-running the
        // plan on it tests the new arrivals and nothing else.
        //
        // A run on the survivors group itself is the case this must not disturb:
        // there the destination is the group being run, moveProfiles sees it and
        // does nothing, and the survivors simply stay where they are.
        const int aliveID = ensureGroup(owner, &Group::alive_group_id, QObject::tr("alive"));
        if (aliveID < 0 || aliveID == group->id) return;
        moveProfiles(group, aliveID, report.survivors);
        // A server that has just passed the whole plan is not serving a
        // sentence, whatever an older run decided about it.
        dataManager->poolSourcesRepo->ClearQuarantineBatch(report.survivors);
        if (log) log(QObject::tr("Moved %1 surviving profiles to the alive group.").arg(report.survivors.size()));
    }

    PipelineReport PipelineRunner::Run(const std::shared_ptr<Group>& group,
                                       const std::shared_ptr<PipelinePlan>& plan,
                                       const std::function<void(const QString&)>& log,
                                       const std::function<bool()>& stopRequested,
                                       const PipelineProgress& progress,
                                       const std::function<bool()>& pauseRequested,
                                       const QList<int>& candidateIDs) {
        PipelineReport report;
        if (group == nullptr || plan == nullptr || testRunner_ == nullptr) {
            report.aborted = true;
            report.abortReason = QObject::tr("nothing to run");
            if (progress.finished) progress.finished();
            return report;
        }

        QString reason;
        if (!referenceIsAlive(group, reason)) {
            report.aborted = true;
            report.abortReason = reason;
            if (log) log(QObject::tr("Run cancelled: %1").arg(reason));
            if (progress.finished) progress.finished();
            return report;
        }

        // Resolved once, before anything is filed: a run on a group that is
        // itself another group's auxiliary - the scheduled re-check of the
        // survivors above all - files into its parent's auxiliaries rather than
        // sprouting a second generation of them.
        const auto owner = filingOwner(group);
        const bool isPool = (owner != nullptr && owner->id == dataManager->settingsRepo->pool_group_id);

        // v2: when this run files what it rejects.
        //
        // "As soon as known" is the one mode that cannot be undone, and the only
        // thing in the whole design that vouches for the connection being sound is
        // the reference server. Without one, the mode is quietly the wrong tool, so
        // it is downgraded to "after each stage" - which at least leaves the
        // per-stage clean-sweep guard able to stop the run before the filing.
        QString timing = RejectTiming::Sanitise(plan->reject_timing);
        if (timing == RejectTiming::Immediate && group->reference_profile_id < 0) {
            timing = RejectTiming::Stage;
            if (log) {
                log(QObject::tr("No reference server, so rejects are filed after each stage instead of "
                                "as soon as they are known: immediate filing cannot be undone, and the "
                                "reference is the only thing that vouches for the connection."));
            }
        }

        RejectFiler filer(*this, group, owner, plan, report, log);

        // The reference is excluded from judgement: a run that can quarantine
        // its own yardstick would break the next run as well.
        QList<int> alive = candidateIDs.isEmpty() ? group->Profiles() : candidateIDs;
        alive.removeAll(group->reference_profile_id);

        QList<int> rejected;
        QHash<int, QString> reasons;

        // Chain profile -> the candidate it rescued. A rescued server used to
        // leave the run the moment the chained retry saved it, so every stage
        // after that - the latency ceiling, the speed floor, the service checks -
        // never saw it, and the chain group filled up with servers nobody had
        // asked AI Studio about. The chains ride along with the survivors
        // instead: the chain is the route the server will actually be used by,
        // so it is the thing to measure.
        QHash<int, int> rescuedChains;

        // v2: the enabled steps, with their stages built up front. Built here rather
        // than one at a time because a step has to know whether the next one is a
        // rescue stage: a rescue stage must be allowed to rescue, so nothing before
        // it may be filed, and no clean sweep before it is a verdict yet.
        struct Step {
            const PlanStage* plan = nullptr;
            std::unique_ptr<Stage> stage;
        };
        std::vector<Step> steps;
        for (const auto& planStage : plan->stages) {
            if (!planStage.enabled) continue;
            steps.push_back(Step{&planStage, MakeStage(planStage.type)});
        }

        // Counted up front so the panel can say "3 of 4" rather than only naming
        // the stage: a run that is on its last stage and one that has barely
        // started look the same otherwise.
        const int stageCount = static_cast<int>(steps.size());
        int stageIndex = 0;

        for (size_t i = 0; i < steps.size(); ++i) {
            const auto& planStage = *steps[i].plan;
            ++stageIndex;

            while (pauseRequested && pauseRequested() && (!stopRequested || !stopRequested())) {
                QThread::msleep(100);
            }

            if (stopRequested && stopRequested()) {
                report.aborted = true;
                report.abortReason = QObject::tr("cancelled");
                break;
            }

            Stage* stage = steps[i].stage.get();
            if (stage == nullptr) {
                // A plan written by a newer build naming a stage this one does
                // not have must not abort the run.
                PipelineReport::StageReport unknown;
                unknown.stageID = planStage.type;
                unknown.displayName = planStage.type;
                unknown.skipped = true;
                unknown.note = QObject::tr("this build has no such stage, so it was skipped");
                report.stages.append(unknown);
                if (log) log(QObject::tr("Skipping unknown stage \"%1\".").arg(planStage.type));
                continue;
            }

            const bool rescue = stage->operatesOnRejected();
            // Whether any later stage is a rescue stage - not merely the next one.
            //
            // A rescue stage must be allowed to rescue, and it cannot build a chain
            // through the reference for a server that has already been filed, let
            // alone deleted. So nothing may be filed while one is still to come. In
            // the shipped order that holds back only the direct ping; in a plan that
            // puts the chained retry last it holds back everything, which is the
            // right answer for that plan rather than an accident of it.
            bool rescueStillToCome = false;
            for (size_t j = i + 1; j < steps.size(); ++j) {
                if (steps[j].stage == nullptr) continue;
                if (!steps[j].stage->operatesOnRejected()) continue;
                rescueStillToCome = true;
                break;
            }

            // The chain group is created only once there is something to put in
            // it. Creating it up front left every pool that never chose a
            // reference server with an auxiliary group that could not, even in
            // principle, ever gain a member - which reads as a broken feature
            // rather than an unconfigured one.
            if (rescue && owner->chain_group_id < 0 && group->reference_profile_id >= 0) {
                ensureGroup(owner, &Group::chain_group_id, QObject::tr("via reference"));
            }

            StageContext ctx;
            ctx.group = group;
            ctx.chainGroupID = owner->chain_group_id;
            ctx.referenceProfileID = group->reference_profile_id;
            ctx.params = planStage.params;
            ctx.testRunner = testRunner_;
            ctx.log = log;
            ctx.stopRequested = stopRequested;
            ctx.pauseRequested = pauseRequested;
            ctx.progress = progress.advanced;

            // A copy rather than a reference: `alive` is reassigned from the
            // stage's result below, and a filter stage also measures the chains
            // an earlier rescue built.
            QList<int> input = rescue ? rejected : alive;
            if (!rescue) {
                for (auto it = rescuedChains.constBegin(); it != rescuedChains.constEnd(); ++it) {
                    input.append(it.key());
                }
            }
            if (input.isEmpty()) {
                PipelineReport::StageReport idle;
                idle.stageID = stage->id();
                idle.displayName = stage->displayName();
                idle.skipped = true;
                idle.note = rescue ? QObject::tr("nothing had been rejected yet, so there was nothing to rescue")
                                   : QObject::tr("no candidates were left by the earlier stages");
                report.stages.append(idle);
                continue;
            }

            // Taken before the stage runs, and used everywhere below instead of
            // input.size(), so the guards read what came in however the lists
            // are rearranged afterwards.
            const int received = static_cast<int>(input.size());

            if (log) log(QObject::tr("Stage \"%1\": %2 profiles.").arg(stage->displayName()).arg(received));
            if (progress.stageStarted) {
                progress.stageStarted(stageIndex, stageCount, stage->displayName(), received);
            }

            // v2: "as soon as known" is suppressed in front of a rescue stage and on
            // the rescue stage itself. A profile filed the moment the direct probe
            // failed is a profile the chained retry can no longer build a chain for -
            // so for the usual direct_ping + chain_ping pair, "immediate" is
            // "after each stage", which is what the editor's hint says too.
            //
            // Held by shared_ptr and captured by value, not by reference. TestRunner's
            // result poller is stopped but never joined, so a tick already in flight
            // can deliver one more result after the sweep has ended - and a callback
            // holding a reference to a local of this loop would then be reading a
            // destroyed object. Held this way, such a late call reaches a filer that
            // has already finished and does nothing, and the profile is filed by the
            // boundary below like any other.
            std::shared_ptr<ImmediateFiler> immediate;
            if (timing == RejectTiming::Immediate && !rescue && !rescueStillToCome) {
                immediate = std::make_shared<ImmediateFiler>(
                    [&filer](const QList<int>& ids, const QHash<int, QString>& why) { filer.File(ids, why); });
                // A rejected chain is not a profile to file: its candidate is, and
                // the chain has to be deleted with it. Both happen at the stage
                // boundary below, so chains are left out of immediate filing.
                const QSet<int> chainIDs(rescuedChains.keyBegin(), rescuedChains.keyEnd());
                ctx.onRejected = [immediate, chainIDs](const int profileID, const QString& reason) {
                    if (chainIDs.contains(profileID)) return;
                    immediate->Add(profileID, reason);
                };
            }

            StageResult outcome = stage->run(ctx, input);

            // Before anything else touches the report: this stops the filer's thread
            // and flushes the tail, so from here on only this thread is writing.
            if (immediate != nullptr) immediate->Finish();

            PipelineReport::StageReport stageReport;
            stageReport.stageID = stage->id();
            stageReport.displayName = stage->displayName();
            stageReport.received = received;
            stageReport.kept = outcome.keep.size();
            stageReport.rejected = outcome.reject.size();
            stageReport.relocated = outcome.relocate.size();
            stageReport.note = outcome.note;
            report.stages.append(stageReport);

            for (auto it = outcome.reasons.constBegin(); it != outcome.reasons.constEnd(); ++it) {
                reasons.insert(it.key(), it.value());
            }

            if (rescue) {
                // "keep" from a rescue stage means "still rejected", so the
                // rejected set is replaced rather than added to.
                rejected = outcome.keep;
                report.relocated += outcome.relocate;
                for (auto it = outcome.chainOf.constBegin(); it != outcome.chainOf.constEnd(); ++it) {
                    rescuedChains.insert(it.value(), it.key());
                }
            } else {
                // Chains and plain survivors come back mixed; only the plain
                // ones are `alive`. A chain the stage turned down takes its
                // candidate with it: the candidate is rejected after all, and
                // the chain is deleted so the chain group keeps meaning "these
                // passed the plan".
                alive.clear();
                for (const int profileID : outcome.keep) {
                    if (!rescuedChains.contains(profileID)) alive.append(profileID);
                }
                rejected += outcome.reject;
                QList<int> deadChains;
                for (const int profileID : outcome.reject) {
                    const int candidateID = rescuedChains.value(profileID, -1);
                    if (candidateID < 0) continue;
                    rejected.removeAll(profileID);
                    rescuedChains.remove(profileID);
                    deadChains.append(profileID);
                    report.relocated.removeAll(candidateID);
                    rejected.append(candidateID);
                    reasons.insert(candidateID, QObject::tr("through the reference: %1")
                                                    .arg(outcome.reasons.value(profileID)));
                    reasons.remove(profileID);
                }
                if (!deadChains.isEmpty()) dataManager->profilesRepo->BatchDeleteProfiles(deadChains);
            }

            // The stage found its own instrument broken. Nothing it decided can
            // be trusted, and neither can "everyone else passed", so the run
            // stops here and files nothing more - the same answer the clean-sweep
            // guard gives, for the same reason.
            if (!outcome.abortRun.isEmpty()) {
                report.aborted = true;
                report.stoppedByGuard = true;
                report.abortReason = QObject::tr("stage \"%1\": %2").arg(stage->displayName(), outcome.abortRun);
                if (log) log(QObject::tr("Run stopped: %1").arg(report.abortReason));
                break;
            }

            // v2: a stop pressed during the stage is noticed here, before anything
            // is filed on the strength of a stage that was cut short. The verdicts
            // the immediate filer reached before the stop were filed as they came
            // (Finish() above flushed its tail); nothing more goes after the stop
            // was asked for. Checked before the guard, too: a partial sweep that
            // rejected everyone it reached is a cancelled run, not a clean sweep.
            if (stopRequested && stopRequested()) {
                report.aborted = true;
                report.abortReason = QObject::tr("cancelled");
                break;
            }

            // v2: the clean-sweep guard, per stage.
            //
            // The same argument as the end-of-run one below, applied where it can
            // still stop something: a stage that rejected everybody with nothing
            // vouching for the connection is describing this end of the wire, not
            // ten servers at once. Not applied in front of a rescue stage - while
            // one is still to come, "nobody survived" is not yet a verdict - and not
            // applied when a reference server has already answered.
            if (!rescue && !rescueStillToCome && group->reference_profile_id < 0 && !isPool &&
                outcome.keep.isEmpty() && outcome.relocate.isEmpty() && received >= kCleanSweepFloor) {
                report.aborted = true;
                report.stoppedByGuard = true;
                report.abortReason =
                    QObject::tr("stage \"%1\" rejected all %2 profiles and no reference server vouches "
                                "for the connection, so the run was stopped. Set a reference server for "
                                "this group, or check that the connection itself works.")
                        .arg(stage->displayName())
                        .arg(received);
                if (log) log(QObject::tr("Run stopped: %1").arg(report.abortReason));
                break;
            }

            // v2: the same guard after a rescue stage, on the accumulated state.
            //
            // The stage before it was excused from the guard because the rescue was
            // still to come; the rescue stage itself only ever hands back what it
            // could not save, so "rejected all" is not its verdict either. But once
            // it has run, the question can be answered: if nobody survived the
            // earlier stages, the rescue rescued nobody, and nothing has been filed
            // yet, then everything the run started with is about to be filed on the
            // word of a stage that rejected all of it without a reference - the
            // exact case the guard exists for. Without this, the shipped order
            // (direct ping, chained retry) filed the whole group on a plain outage.
            if (rescue && !rescueStillToCome && group->reference_profile_id < 0 && !isPool && alive.isEmpty() &&
                report.relocated.isEmpty() && filer.FiledCount() == 0 && rejected.size() >= kCleanSweepFloor) {
                report.aborted = true;
                report.stoppedByGuard = true;
                report.abortReason =
                    QObject::tr("all %1 profiles failed and no reference server vouches for the "
                                "connection, so the run was stopped. Set a reference server for this "
                                "group, or check that the connection itself works.")
                        .arg(rejected.size());
                if (log) log(QObject::tr("Run stopped: %1").arg(report.abortReason));
                break;
            }

            // v2: the filing boundary. Held back while a rescue stage is still to
            // come; otherwise everything rejected so far and not yet filed goes now.
            if (timing != RejectTiming::End && !rescueStillToCome) {
                filer.File(rejected, reasons);
            }
        }

        // A cancelled run files nothing more. Half a plan is not a verdict: the
        // profiles a later stage never reached would be filed as if they had
        // passed it, and for the pool that means moving them out of the group
        // whose whole meaning is "not judged yet" - so no later run would ever
        // look at them again.
        //
        // v2: "nothing" is now "nothing more". What an earlier stage already filed
        // cannot be taken back, and a report claiming otherwise would be worse than
        // one that says how many.
        if (report.aborted) {
            report.alreadyFiled = filer.FiledCount();
            // Only what was really filed: the restore button acts on the quarantine
            // group, and offering to restore a profile that never left its group
            // would add a duplicate rather than undo anything.
            report.rejected = filer.Filed();
            // Merged, never assigned: the filer has already recorded a reason for
            // everything it filed, and overwriting the map would drop any it knows
            // about that the stage loop had not got round to merging.
            for (auto it = reasons.constBegin(); it != reasons.constEnd(); ++it) {
                report.reasons.insert(it.key(), it.value());
            }
            report.survivors.clear();
            // A guard stop is not a cancel: the run was stopped by its own rule,
            // and the line that says so has just been logged. Only the count of
            // what was already filed is still worth a line here.
            if (log) {
                if (report.stoppedByGuard) {
                    if (report.alreadyFiled > 0) {
                        log(QObject::tr("Run stopped; %1 profiles were already filed.").arg(report.alreadyFiled));
                    }
                } else {
                    log(report.alreadyFiled == 0
                            ? QObject::tr("Cancelled, so nothing was moved.")
                            : QObject::tr("Cancelled; %1 profiles were already filed.").arg(report.alreadyFiled));
                }
            }
            report.quarantineGroupID = owner->quarantine_group_id;
            report.chainGroupID = owner->chain_group_id;
            report.sourceGroupID = group->id;
            if (progress.finished) progress.finished();
            return report;
        }

        report.survivors = alive;
        report.rejected = rejected;
        // v2: merged rather than assigned - the filer has already recorded the
        // reasons of everything it filed during the run.
        for (auto it = reasons.constBegin(); it != reasons.constEnd(); ++it) {
            report.reasons.insert(it.key(), it.value());
        }
        report.alreadyFiled = filer.FiledCount();
        report.sourceGroupID = group->id;

        // A clean sweep with nothing to vouch for the connection is not a
        // verdict, it is a symptom. Every server in a group failing at the same
        // moment says far more about this end than about all of them at once,
        // and a scheduled run nobody is watching would file the entire group
        // into quarantine on the strength of it.
        //
        // Seen for real: a setting the core could not parse made every test
        // config invalid, so all 1706 profiles came back unmeasured and the run
        // condemned the lot in under a second. Nothing about that outcome looked
        // wrong from inside - the probes really did all fail.
        //
        // A reference server is exactly what settles the question, which is why
        // this only applies when there is none: when one is set it has already
        // been proved reachable before the first stage ran, so a sweep that
        // still fails everything is telling the truth.
        //
        // v2: the per-stage guard above fires first in almost every case; this one
        // still catches the run whose last stage was a rescue stage, where the
        // per-stage check deliberately holds its judgement.
        if (group->reference_profile_id < 0 && !isPool && report.survivors.isEmpty() &&
            report.relocated.isEmpty() && report.totalReceived() >= kCleanSweepFloor) {
            report.aborted = true;
            report.stoppedByGuard = true;
            // v2: only what was never filed is taken back off the list; without a
            // reference the timing can only be "end" or "stage", and under "stage"
            // an earlier stage may already have moved some - so the message must
            // not claim that nothing was, when something was.
            report.rejected = filer.Filed();
            report.alreadyFiled = filer.FiledCount();
            report.abortReason =
                report.alreadyFiled == 0
                    ? QObject::tr("all %1 profiles failed and no reference server vouches for the "
                                  "connection, so nothing was moved. Set a reference server for this "
                                  "group, or check that the connection itself works.")
                          .arg(report.totalReceived())
                    : QObject::tr("all %1 profiles failed and no reference server vouches for the "
                                  "connection, so nothing more was moved; %2 had already been filed "
                                  "after an earlier stage. Set a reference server for this group, or "
                                  "check that the connection itself works.")
                          .arg(report.totalReceived())
                          .arg(report.alreadyFiled);
            if (log) log(QObject::tr("Nothing more filed: %1").arg(report.abortReason));
            report.quarantineGroupID = owner->quarantine_group_id;
            report.chainGroupID = owner->chain_group_id;
            if (progress.finished) progress.finished();
            return report;
        }

        fileResults(group, owner, plan, report, filer, log);
        report.alreadyFiled = filer.FiledCount();
        if (progress.finished) progress.finished();

        // Read after filing: fileResults is what creates the groups on demand.
        report.quarantineGroupID = owner->quarantine_group_id;
        report.chainGroupID = owner->chain_group_id;
        report.aliveGroupID = owner->alive_group_id;
        return report;
    }
} // namespace Configs
