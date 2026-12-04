#include "include/testing/pipeline/PipelineRunner.h"

#include "include/database/GroupRoles.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/TestCheckpointsRepo.h"
#include "include/testing/pipeline/TestCheckpoint.h"
#include "include/database/entities/Group.h"
#include "include/database/entities/PipelinePlan.h"
#include "include/global/Configs.hpp"
#include "include/global/Const.hpp"
#include "include/global/Utils.hpp"
#include "include/ui/mainWindow/TestRunner.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QMutexLocker>
#include <QSemaphore>
#include <QSet>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <memory>
#include <utility>
#include <vector>

namespace Configs {
    namespace {
        // A clean sweep with nothing to vouch for the connection is not a verdict,
        // it is a symptom - see the long note at the end of Run(). Ten is the
        // smallest group the argument holds for.
        constexpr int kCleanSweepFloor = 10;

        ProfileTestMarker makeMarker(const QString& stageID, const int testedProfileID,
                                     const bool passed, const QString& reason) {
            ProfileTestMarker marker;
            marker.stage_id = stageID;
            marker.passed = passed;
            marker.reason = reason;
            marker.measured_at = QDateTime::currentSecsSinceEpoch();
            const auto tested = dataManager->profilesRepo->GetProfile(testedProfileID);
            if (tested == nullptr) return marker;

            const bool latencyStage = stageID == QLatin1String(TestMarkerIDs::DirectPing) ||
                                      stageID == QLatin1String(TestMarkerIDs::ChainPing) ||
                                      stageID == QLatin1String(TestMarkerIDs::MaxLatency) ||
                                      stageID == QLatin1String(TestMarkerIDs::ReferencePreflight);
            if (latencyStage && tested->latency > 0) marker.latency_ms = tested->latency;

            const bool speedStage = stageID == QLatin1String(TestMarkerIDs::MinSpeed) ||
                                    stageID == QLatin1String(TestMarkerIDs::ReferenceSpeed) ||
                                    stageID == QLatin1String(TestMarkerIDs::ReferencePreflight);
            // Zero can mean "this direction was not requested", so only a
            // positive rate is displayed as a metric. The pass/fail verdict is
            // independent and still covers a measured zero.
            if (speedStage && tested->dl_bps > 0) marker.dl_bps = tested->dl_bps;
            if (speedStage && tested->ul_bps > 0) marker.ul_bps = tested->ul_bps;
            return marker;
        }

        bool recordStageMarkers(const QString& stageID, const StageResult& outcome, const bool rescue,
                                const QHash<int, int>& rescuedChains) {
            QList<QPair<int, ProfileTestMarker>> entries;
            QSet<QString> seen;
            const auto add = [&entries, &seen](const int profileID, const int testedProfileID,
                                               const QString& markerStage, const bool passed,
                                               const QString& reason) {
                if (profileID < 0 || testedProfileID < 0) return;
                const QString key = QStringLiteral("%1:%2").arg(profileID).arg(markerStage);
                if (seen.contains(key)) return;
                seen.insert(key);
                entries.append(qMakePair(profileID,
                                         makeMarker(markerStage, testedProfileID, passed, reason)));
            };

            if (rescue) {
                for (const int candidateID : outcome.relocate) {
                    const int chainID = outcome.chainOf.value(candidateID, candidateID);
                    add(candidateID, chainID, stageID, true, {});
                    if (chainID != candidateID) add(chainID, chainID, stageID, true, {});
                }
                for (const int candidateID : outcome.keep) {
                    if (outcome.undecided.contains(candidateID)) continue;
                    const int chainID = outcome.chainOf.value(candidateID, candidateID);
                    const auto reason = outcome.reasons.value(candidateID,
                                                              QObject::tr("no response through the reference server"));
                    add(candidateID, chainID, stageID, false, reason);
                    if (chainID != candidateID) add(chainID, chainID, stageID, false, reason);
                }
            } else {
                const auto record = [&](const int profileID, const bool passed) {
                    if (outcome.undecided.contains(profileID)) return;
                    const auto reason = passed ? QString() : outcome.reasons.value(profileID);
                    add(profileID, profileID, stageID, passed, reason);
                    const int candidateID = rescuedChains.value(profileID, -1);
                    if (candidateID < 0) return;
                    add(candidateID, profileID, stageID, passed, reason);
                    if (stageID == QLatin1String(TestMarkerIDs::MinSpeed)) {
                        const auto chain = dataManager->profilesRepo->GetProfile(profileID);
                        const bool measured = chain != nullptr && (chain->dl_bps > 0 || chain->ul_bps > 0);
                        add(candidateID, profileID, QLatin1String(TestMarkerIDs::ReferenceSpeed), measured,
                            measured ? QString() : reason);
                    }
                };
                for (const int profileID : outcome.keep) record(profileID, true);
                for (const int profileID : outcome.reject) record(profileID, false);
            }
            return dataManager->profilesRepo->SaveTestMarkersBatch(entries);
        }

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

        class CheckpointTracker {
        public:
            CheckpointTracker(int groupId, int planId, int stageIndex, int totalStages,
                              const std::string& stageId, bool rescue,
                              const QList<int>& inputIds,
                              const std::vector<int>& initialCompleted,
                              const QList<int>& initialAlive,
                              const QList<int>& initialRejected,
                              const QHash<int, QString>& initialReasons,
                              const QHash<int, int>& initialRescuedChains)
                : rescue_(rescue) {
                rec_.groupId = groupId;
                rec_.planId = planId;
                rec_.mode = "pipeline";
                rec_.stageIndex = stageIndex;
                rec_.totalStages = totalStages;
                rec_.stageId = stageId;
                rec_.targetIds.reserve(inputIds.size());
                for (const int id : inputIds) rec_.targetIds.push_back(id);
                rec_.completedIds = initialCompleted;
                for (const int id : initialAlive) rec_.aliveIds.push_back(id);
                for (const int id : initialRejected) rec_.rejectedIds.push_back(id);
                for (auto it = initialReasons.constBegin(); it != initialReasons.constEnd(); ++it) {
                    rec_.reasons[it.key()] = it.value().toStdString();
                }
                for (auto it = initialRescuedChains.constBegin(); it != initialRescuedChains.constEnd(); ++it) {
                    rec_.rescuedChains[it.key()] = it.value();
                }
                timer_.start();
            }

            void RecordVerdict(int profileID, bool passed, const QString& reason) {
                TestCheckpointRecord snapshot;
                bool shouldFlush = false;
                {
                    QMutexLocker lock(&mu_);
                    AppendUniqueCompletedIds(rec_.completedIds, {profileID});
                    if (!rescue_) {
                        if (passed) {
                            if (std::find(rec_.aliveIds.begin(), rec_.aliveIds.end(), profileID) == rec_.aliveIds.end()) {
                                rec_.aliveIds.push_back(profileID);
                            }
                            rec_.rejectedIds.erase(std::remove(rec_.rejectedIds.begin(), rec_.rejectedIds.end(), profileID),
                                                   rec_.rejectedIds.end());
                            rec_.reasons.erase(profileID);
                        } else {
                            rec_.aliveIds.erase(std::remove(rec_.aliveIds.begin(), rec_.aliveIds.end(), profileID),
                                                rec_.aliveIds.end());
                            if (std::find(rec_.rejectedIds.begin(), rec_.rejectedIds.end(), profileID) == rec_.rejectedIds.end()) {
                                rec_.rejectedIds.push_back(profileID);
                            }
                            if (!reason.isEmpty()) rec_.reasons[profileID] = reason.toStdString();
                        }
                    } else {
                        if (!passed && !reason.isEmpty()) rec_.reasons[profileID] = reason.toStdString();
                    }
                    ++pendingWrites_;
                    if (pendingWrites_ >= 15 || timer_.elapsed() >= 2000) {
                        rec_.updatedAt = QDateTime::currentSecsSinceEpoch();
                        snapshot = rec_;
                        pendingWrites_ = 0;
                        timer_.restart();
                        shouldFlush = true;
                    }
                }
                if (shouldFlush && dataManager->testCheckpointsRepo != nullptr) {
                    dataManager->testCheckpointsRepo->Save(snapshot);
                }
            }

            void FlushNow() {
                TestCheckpointRecord snapshot;
                {
                    QMutexLocker lock(&mu_);
                    rec_.updatedAt = QDateTime::currentSecsSinceEpoch();
                    snapshot = rec_;
                    pendingWrites_ = 0;
                    timer_.restart();
                }
                if (dataManager->testCheckpointsRepo != nullptr) {
                    dataManager->testCheckpointsRepo->Save(snapshot);
                }
            }

            void FlushBoundary(const QList<int>& alive, const QList<int>& rejected,
                               const QHash<int, QString>& reasons, const QHash<int, int>& rescuedChains,
                               int nextStageIndex) {
                TestCheckpointRecord snapshot;
                {
                    QMutexLocker lock(&mu_);
                    rec_.stageIndex = nextStageIndex;
                    rec_.completedIds.clear();
                    rec_.targetIds.clear();
                    rec_.aliveIds.clear();
                    for (const int id : alive) rec_.aliveIds.push_back(id);
                    rec_.rejectedIds.clear();
                    for (const int id : rejected) rec_.rejectedIds.push_back(id);
                    rec_.reasons.clear();
                    for (auto it = reasons.constBegin(); it != reasons.constEnd(); ++it) {
                        rec_.reasons[it.key()] = it.value().toStdString();
                    }
                    rec_.rescuedChains.clear();
                    for (auto it = rescuedChains.constBegin(); it != rescuedChains.constEnd(); ++it) {
                        rec_.rescuedChains[it.key()] = it.value();
                    }
                    rec_.updatedAt = QDateTime::currentSecsSinceEpoch();
                    snapshot = rec_;
                    pendingWrites_ = 0;
                    timer_.restart();
                }
                if (dataManager->testCheckpointsRepo != nullptr) {
                    dataManager->testCheckpointsRepo->Save(snapshot);
                }
            }

        private:
            bool rescue_ = false;
            QMutex mu_;
            TestCheckpointRecord rec_;
            int pendingWrites_ = 0;
            QElapsedTimer timer_;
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

        // Testing is deliberately non-destructive. The durable per-stage
        // markers are written by recordStageMarkers; this class now only
        // de-duplicates the human-readable report across the legacy timings.
        for (const int profileID : fresh) {
            filedOrder_.append(profileID);
            report_.destinations.insert(profileID, QObject::tr("kept in place · marked"));
            if (reasons.contains(profileID) && !report_.reasons.contains(profileID)) {
                report_.reasons.insert(profileID, reasons.value(profileID));
            }
        }
        return static_cast<int>(fresh.size());
    }

    bool PipelineRunner::referenceIsAlive(const std::shared_ptr<Group>& group, QString& reason) {
        const int referenceID = group->reference_profile_id;
        if (referenceID < 0) return true;

        const auto reference = dataManager->profilesRepo->GetProfile(referenceID);
        if (reference == nullptr) {
            reason = QObject::tr("the reference server (id %1) no longer exists. Pick a new one; it may "
                                 "belong to any group.")
                         .arg(referenceID);
            return false;
        }

        auto urlReported = std::make_shared<std::atomic<bool>>(false);
        QSemaphore pingFinished;
        testRunner_->runUrlTests(
            {referenceID}, [&pingFinished] { pingFinished.release(); },
            [urlReported, referenceID](const int profileID) {
                if (profileID == referenceID) urlReported->store(true);
            });
        pingFinished.acquire();

        const auto afterPing = dataManager->profilesRepo->GetProfile(referenceID);
        if (!urlReported->load()) {
            reason = QObject::tr("the reference server could not be measured, so this run has no fresh "
                                 "connection check to trust");
            return false;
        }
        if (afterPing == nullptr || afterPing->latency <= 0) {
            reason = QObject::tr("the reference server did not answer, so the connection itself is suspect");
            const auto marker = makeMarker(QLatin1String(TestMarkerIDs::ReferencePreflight), referenceID,
                                           false, reason);
            dataManager->profilesRepo->SaveTestMarker(referenceID, marker);
            return false;
        }

        // Ping alone does not establish a usable yardstick: a route can answer
        // a tiny request and still be unable to carry the chained traffic. Use
        // the ordinary simple-download endpoint and require a fresh measurement.
        TestRunner::SpeedTestOptions speed;
        speed.mode = TestConfig::SIMPLEDL;
        auto speedReported = std::make_shared<std::atomic<bool>>(false);
        QSemaphore speedFinished;
        testRunner_->runSpeedTests(
            {referenceID}, speed, [&speedFinished] { speedFinished.release(); },
            [speedReported, referenceID](const int profileID) {
                if (profileID == referenceID) speedReported->store(true);
            });
        speedFinished.acquire();

        if (!speedReported->load()) {
            reason = QObject::tr("the reference server answered ping, but its download speed could not "
                                 "be measured; no stale speed result was accepted");
            return false;
        }
        const auto afterSpeed = dataManager->profilesRepo->GetProfile(referenceID);
        const bool hasThroughput = afterSpeed != nullptr &&
                                   (afterSpeed->dl_bps > 0 || afterSpeed->ul_bps > 0);
        if (!hasThroughput) {
            reason = QObject::tr("the reference server answered ping but transferred no measurable data, "
                                 "so it is not a working speed reference");
            const auto marker = makeMarker(QLatin1String(TestMarkerIDs::ReferencePreflight), referenceID,
                                           false, reason);
            dataManager->profilesRepo->SaveTestMarker(referenceID, marker);
            return false;
        }

        QList<QPair<int, ProfileTestMarker>> markers;
        markers.append(qMakePair(referenceID,
                                 makeMarker(QLatin1String(TestMarkerIDs::ReferencePreflight), referenceID,
                                            true, {})));
        markers.append(qMakePair(referenceID,
                                 makeMarker(QLatin1String(TestMarkerIDs::ReferenceSpeed), referenceID,
                                            true, {})));
        dataManager->profilesRepo->SaveTestMarkersBatch(markers);
        return true;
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

    void PipelineRunner::fileResults(const std::shared_ptr<Group>&,
                                     const std::shared_ptr<Group>&,
                                     const std::shared_ptr<PipelinePlan>&,
                                     PipelineReport& report,
                                     RejectFiler& filer,
                                     const std::function<void(const QString&)>&) {
        // Survivors, rejects and rescued candidates all remain in their source
        // groups. Their markers, rather than auxiliary-group membership, are
        // now the result of the run.
        filer.File(report.rejected, report.reasons);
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

        if ((plan->delete_rejected || plan->blacklist_rejected) && log) {
            log(QObject::tr("Legacy delete/blacklist options in this plan are ignored: testing keeps "
                            "every address in place and records markers instead."));
        }

        QString reason;
        const bool referenceReady = referenceIsAlive(group, reason);
        const bool cancelledDuringPreflight = stopRequested && stopRequested();
        if (cancelledDuringPreflight || !referenceReady) {
            report.aborted = true;
            report.abortReason = cancelledDuringPreflight ? QObject::tr("cancelled") : reason;
            if (log) log(QObject::tr("Run cancelled: %1").arg(report.abortReason));
            if (progress.finished) progress.finished();
            return report;
        }

        // Resolved once, before anything is filed: a run on a group that is
        // itself another group's auxiliary - the scheduled re-check of the
        // survivors above all - files into its parent's auxiliaries rather than
        // sprouting a second generation of them.
        const auto owner = filingOwner(group);
        const bool isPool = (owner != nullptr && owner->id == dataManager->settingsRepo->pool_group_id);

        // Legacy timing only controls when report rows are coalesced now. It has
        // no destructive side effect; durable stage markers are committed after
        // each trusted stage regardless of this setting.
        const QString timing = RejectTiming::Sanitise(plan->reject_timing);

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
        const bool persistCheckpoint = candidateIDs.isEmpty() && dataManager->testCheckpointsRepo != nullptr;

        int resumeStepIndex = 0;
        std::vector<int> resumedStageCompleted;
        QSet<int> resumedRejectedSet;
        if (persistCheckpoint && !steps.empty()) {
            const auto saved = dataManager->testCheckpointsRepo->Load(group->id);
            if (saved.has_value() && saved->mode == "pipeline" &&
                (saved->planId == plan->id || saved->planId < 0)) {
                const QList<int> currentList = group->Profiles();
                const QSet<int> validSet(currentList.begin(), currentList.end());

                if (!saved->aliveIds.empty() || !saved->rejectedIds.empty()) {
                    QList<int> restoredAlive;
                    for (const int id : saved->aliveIds) {
                        if (validSet.contains(id) && id != group->reference_profile_id) restoredAlive.append(id);
                    }
                    QList<int> restoredRejected;
                    for (const int id : saved->rejectedIds) {
                        if (validSet.contains(id) && id != group->reference_profile_id) {
                            restoredRejected.append(id);
                            resumedRejectedSet.insert(id);
                        }
                    }
                    alive = std::move(restoredAlive);
                    rejected = std::move(restoredRejected);
                }
                for (const auto& [id, msg] : saved->reasons) {
                    if (validSet.contains(id)) reasons.insert(id, QString::fromStdString(msg));
                }
                for (const auto& [chainId, candId] : saved->rescuedChains) {
                    if (validSet.contains(candId) && dataManager->profilesRepo->GetProfile(chainId) != nullptr) {
                        rescuedChains.insert(chainId, candId);
                    }
                }
                resumeStepIndex = std::clamp(saved->stageIndex, 0, stageCount - 1);
                resumedStageCompleted = saved->completedIds;
                if (log) {
                    log(QObject::tr("Resuming interrupted pipeline from stage %1 of %2 (%3 already processed in stage).")
                            .arg(resumeStepIndex + 1)
                            .arg(stageCount)
                            .arg(resumedStageCompleted.size()));
                }
            }
        }

        int stageIndex = 0;

        for (size_t i = 0; i < steps.size(); ++i) {
            const auto& planStage = *steps[i].plan;
            ++stageIndex;
            if (static_cast<int>(i) < resumeStepIndex) continue;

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

            QList<int> stageInput = input;
            QList<int> preKeep;
            QList<int> preReject;
            QList<int> preRelocate;
            QHash<int, int> preChainOf;
            if (static_cast<int>(i) == resumeStepIndex && !resumedStageCompleted.empty()) {
                const QSet<int> completedSet(resumedStageCompleted.begin(), resumedStageCompleted.end());
                QList<int> remainingInput;
                for (const int id : input) {
                    if (!completedSet.contains(id)) {
                        remainingInput.append(id);
                        continue;
                    }
                    if (rescue) {
                        const int chainID = rescuedChains.key(id, -1);
                        if (chainID >= 0) {
                            preRelocate.append(id);
                            preChainOf.insert(id, chainID);
                        } else {
                            preKeep.append(id);
                        }
                    } else {
                        if (resumedRejectedSet.contains(id)) preReject.append(id);
                        else preKeep.append(id);
                    }
                }
                stageInput = std::move(remainingInput);
                if (log && stageInput.size() < input.size()) {
                    log(QObject::tr("Stage \"%1\": %2 of %3 profiles remaining after checkpoint.")
                            .arg(stage->displayName())
                            .arg(stageInput.size())
                            .arg(input.size()));
                }
            }

            std::shared_ptr<CheckpointTracker> tracker;
            if (persistCheckpoint) {
                const auto initCompleted = (static_cast<int>(i) == resumeStepIndex)
                                               ? resumedStageCompleted
                                               : std::vector<int>{};
                tracker = std::make_shared<CheckpointTracker>(
                    group->id, plan->id, static_cast<int>(i), stageCount,
                    stage->id().toStdString(), rescue, input, initCompleted,
                    alive, rejected, reasons, rescuedChains);
                ctx.onItemVerdict = [tracker](const int profileID, const bool passed, const QString& why) {
                    tracker->RecordVerdict(profileID, passed, why);
                };
            }

            StageResult outcome;
            if (!stageInput.isEmpty()) {
                outcome = stage->run(ctx, stageInput);
            }
            if (!preKeep.isEmpty() || !preReject.isEmpty() || !preRelocate.isEmpty()) {
                outcome.keep = preKeep + outcome.keep;
                outcome.reject = preReject + outcome.reject;
                outcome.relocate = preRelocate + outcome.relocate;
                for (auto it = preChainOf.constBegin(); it != preChainOf.constEnd(); ++it) {
                    outcome.chainOf.insert(it.key(), it.value());
                }
                for (const int id : preReject) {
                    if (reasons.contains(id) && !outcome.reasons.contains(id)) {
                        outcome.reasons.insert(id, reasons.value(id));
                    }
                }
            }
            if (tracker != nullptr) tracker->FlushNow();

            // Before anything else touches the report: this stops the filer's thread
            // and flushes the tail, so from here on only this thread is writing.
            if (immediate != nullptr) immediate->Finish();
            // The filtering update below removes rejected chains from this map;
            // marker recording still needs their original candidate ids.
            const QHash<int, int> markerChains = rescuedChains;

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
                const QSet<int> rescuedCandidates(outcome.relocate.begin(), outcome.relocate.end());
                for (auto it = outcome.chainOf.constBegin(); it != outcome.chainOf.constEnd(); ++it) {
                    if (rescuedCandidates.contains(it.key())) rescuedChains.insert(it.value(), it.key());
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
                for (const int profileID : outcome.reject) {
                    const int candidateID = rescuedChains.value(profileID, -1);
                    if (candidateID < 0) continue;
                    rejected.removeAll(profileID);
                    rescuedChains.remove(profileID);
                    report.relocated.removeAll(candidateID);
                    rejected.append(candidateID);
                    reasons.insert(candidateID, QObject::tr("through the reference: %1")
                                                    .arg(outcome.reasons.value(profileID)));
                    reasons.remove(profileID);
                }
                // Failed helpers stay in the chain group with their markers;
                // testing never deletes a profile. They are removed only from
                // this run's later stages, not from the user's database.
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

            // Only trusted, completed stage outcomes become durable markers.
            // Guards above deliberately break before this point, so an outage or
            // a broken service check cannot be persisted as a per-server verdict.
            if (recordStageMarkers(stage->id(), outcome, rescue, markerChains) && progress.markersChanged) {
                progress.markersChanged();
            }
            if (tracker != nullptr && i + 1 < steps.size()) {
                tracker->FlushBoundary(alive, rejected, reasons, rescuedChains, static_cast<int>(i + 1));
            }

            // The legacy filing boundary now records report entries only; the
            // markers above are the verdict, and no profile is deleted or moved.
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
            if (persistCheckpoint && !dataManager->settingsRepo->prepare_exit) {
                dataManager->testCheckpointsRepo->Clear(group->id);
            }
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
            if (persistCheckpoint && !dataManager->settingsRepo->prepare_exit) {
                dataManager->testCheckpointsRepo->Clear(group->id);
            }
            if (progress.finished) progress.finished();
            return report;
        }

        fileResults(group, owner, plan, report, filer, log);
        report.alreadyFiled = filer.FiledCount();
        if (persistCheckpoint && !dataManager->settingsRepo->prepare_exit) {
            dataManager->testCheckpointsRepo->Clear(group->id);
        }
        if (progress.finished) progress.finished();

        // Read after filing: fileResults is what creates the groups on demand.
        report.quarantineGroupID = owner->quarantine_group_id;
        report.chainGroupID = owner->chain_group_id;
        report.aliveGroupID = owner->alive_group_id;
        return report;
    }
} // namespace Configs
