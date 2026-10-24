#include "include/testing/pipeline/stages/LatencyStages.h"

#include "include/database/ProfilesRepo.h"
#include "include/global/Configs.hpp"
#include "include/ui/mainWindow/TestRunner.h"

#include <QSemaphore>

namespace Configs {
    namespace {
        // TestRunner reports latency by writing it back onto the profile:
        //   > 0  measured
        //   -1   the probe failed
        //    0   the run was cancelled before this profile was measured
        // Zero is deliberately not a failure. A cancelled sweep must not be
        // read as a verdict on servers it never got to.
        constexpr int kLatencyFailed = -1;
        constexpr int kLatencyUnmeasured = 0;

        int latencyOf(int profileID) {
            const auto profile = dataManager->profilesRepo->GetProfile(profileID);
            return profile == nullptr ? kLatencyFailed : profile->latency;
        }
    } // namespace

    QString DirectPingStage::displayName() const {
        return QObject::tr("Direct ping");
    }

    StageResult DirectPingStage::run(const StageContext& ctx, const QList<int>& candidates) {
        StageResult result;
        if (candidates.isEmpty() || ctx.testRunner == nullptr) {
            result.keep = candidates;
            return result;
        }

        // runUrlTests drives the core on its own thread and calls back when the
        // whole sweep is done. The pipeline already runs off the UI thread, so
        // waiting here is what keeps the stages sequential and readable.
        //
        // v2: with reject timing "as soon as known", the per-profile callback lets
        // the runner file a failure while the rest of the sweep is still running.
        // The verdict below is reached again over every candidate, so the report
        // is identical either way - this only moves the moment, never the decision.
        //
        // A copy of the callback, not a reference to ctx: TestRunner's poller is
        // stopped but not joined, so one more result can land after this function
        // has returned, and the copy is what keeps that call from reading a
        // destroyed local. The runner's end of the callback tolerates it.
        std::function<void(int)> immediate;
        if (ctx.onRejected) {
            immediate = [onRejected = ctx.onRejected](const int profileID) {
                if (latencyOf(profileID) < 0) {
                    onRejected(profileID, QObject::tr("no response on a direct probe"));
                }
            };
        }

        QSemaphore finished;
        ctx.testRunner->runUrlTests(candidates, [&finished] { finished.release(); }, immediate);
        finished.acquire();

        for (const int profileID : candidates) {
            const int latency = latencyOf(profileID);
            if (latency > 0 || latency == kLatencyUnmeasured) {
                result.keep.append(profileID);
                continue;
            }
            result.Reject(profileID, QObject::tr("no response on a direct probe"));
        }
        return result;
    }

    QString MaxLatencyStage::displayName() const {
        return QObject::tr("Latency ceiling");
    }

    StageResult MaxLatencyStage::run(const StageContext& ctx, const QList<int>& candidates) {
        StageResult result;
        const int ceiling = ctx.params["max_ms"].toInt(0);
        // No ceiling configured is not a ceiling of zero. Treating it as one
        // would throw away the entire subscription.
        if (ceiling <= 0) {
            result.note = QObject::tr("no ceiling is configured, so nothing was measured against one");
            result.keep = candidates;
            return result;
        }

        for (const int profileID : candidates) {
            const int latency = latencyOf(profileID);
            // Unmeasured profiles pass: this stage judges speed, and it has no
            // measurement to judge. Reachability was the previous stage's job.
            if (latency <= 0 || latency <= ceiling) {
                result.keep.append(profileID);
                continue;
            }
            result.Reject(profileID, QObject::tr("latency %1 ms above the %2 ms ceiling")
                                         .arg(latency)
                                         .arg(ceiling));
        }
        return result;
    }
} // namespace Configs
