// v2: pipeline v2, the speed floor.

#include "include/testing/pipeline/stages/SpeedStages.h"

#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/global/Configs.hpp"
#include "include/global/Const.hpp"
#include "include/testing/pipeline/SpeedFloorPlan.h"
#include "include/ui/mainWindow/TestRunner.h"

#include <QMutex>
#include <QMutexLocker>
#include <QSemaphore>
#include <QSet>
#include <QStringList>

#include <memory>

namespace Configs {
    namespace {
        // A megabit per second in bytes per second. The thresholds are in Mbps
        // because that is the unit the speeds are already displayed in; the
        // measurement is in bytes per second because that is what the core counts.
        constexpr double kBytesPerMbit = 1000000.0 / 8.0;

        double toMbps(const qint64 bps) { return static_cast<double>(bps) * 8.0 / 1000000.0; }

        QString formatMbps(const double mbps) {
            return QStringLiteral("%1").arg(mbps, 0, 'f', mbps < 10.0 ? 2 : 1);
        }

        // TestRunner writes throughput back onto the profile the same way it
        // writes latency:
        //    > 0  measured
        //     -1  the test ran and failed
        //      0  never measured - a cancelled sweep, or a direction this mode
        //         did not test
        // Zero on a row this sweep did not report back must not be read as a
        // verdict, for the same reason a cancelled latency sweep is not one -
        // which is why only reported rows are judged at all (see verdictFor).
        constexpr qint64 kSpeedFailed = -1;

        struct SweepState {
            QMutex mutex;
            QSet<int> decided;
            int done = 0;
        };
    } // namespace

    QString MinSpeedStage::displayName() const {
        return QObject::tr("Speed floor");
    }

    StageResult MinSpeedStage::run(const StageContext& ctx, const QList<int>& candidates) {
        StageResult result;

        const int minDlMbps = ctx.params["min_dl_mbps"].toInt(0);
        const int minUlMbps = ctx.params["min_ul_mbps"].toInt(0);
        // No floor is not a floor of zero, exactly as with the latency ceiling:
        // taking it as one would condemn the whole group.
        if (minDlMbps <= 0 && minUlMbps <= 0) {
            result.note = QObject::tr("no floor is configured, so nothing was measured against one");
            result.keep = candidates;
            for (const int profileID : candidates) result.undecided.insert(profileID);
            return result;
        }

        if (candidates.isEmpty() || ctx.testRunner == nullptr) {
            result.keep = candidates;
            for (const int profileID : candidates) result.undecided.insert(profileID);
            return result;
        }

        TestRunner::SpeedTestOptions opts;
        // Which directions have to be measured is decided by the floors; see
        // SpeedFloorPlan. An upload floor cannot be met by a plain download, and
        // dropping it - which is what this stage used to do - let a server pass on
        // download alone.
        const auto plan = PlanSpeedFloor(minDlMbps, minUlMbps,
                                        ctx.params["mode"].toString(QStringLiteral("simple")) ==
                                            QLatin1String("full"));
        switch (plan.mode) {
            case SpeedFloorMode::SimpleDownload: opts.mode = TestConfig::SIMPLEDL; break;
            case SpeedFloorMode::SpeedtestDownload: opts.mode = TestConfig::DL; break;
            case SpeedFloorMode::SpeedtestUpload: opts.mode = TestConfig::UL; break;
            case SpeedFloorMode::SpeedtestDownloadAndUpload: opts.mode = TestConfig::FULL; break;
        }
        opts.timeoutMs = ctx.params["timeout_ms"].toInt(0);

        const int perProfileTimeoutMs =
            opts.timeoutMs > 0 ? opts.timeoutMs : dataManager->settingsRepo->speed_test_timeout_ms;

        // The safety catch. This stage is sequential and slow, so a plan that is
        // fine on a subscription of thirty is a quarter of an hour on a pool of
        // three hundred - and a scheduled run nobody is watching would simply sit
        // there. Skipping with a note beats running for an hour unasked.
        const int maxCandidates = ctx.params["max_candidates"].toInt(0);
        if (maxCandidates > 0 && candidates.size() > maxCandidates) {
            result.note = QObject::tr("%1 candidates is more than the limit of %2, so the stage was "
                                      "skipped")
                              .arg(candidates.size())
                              .arg(maxCandidates);
            if (ctx.log) ctx.log(QObject::tr("Speed floor skipped: %1.").arg(result.note));
            result.keep = candidates;
            for (const int profileID : candidates) result.undecided.insert(profileID);
            return result;
        }

        // Said before the measuring starts, because this is the number the reader
        // wants before deciding whether to let it run.
        const int estimateSeconds =
            static_cast<int>(static_cast<qint64>(candidates.size()) * perProfileTimeoutMs / 1000);
        const QString estimate =
            QObject::tr("%1 profiles, ≈ %2 s at most").arg(candidates.size()).arg(estimateSeconds);
        if (ctx.log) ctx.log(QObject::tr("Speed floor: %1.").arg(estimate));

        const qint64 dlFloorBps = static_cast<qint64>(minDlMbps * kBytesPerMbit);
        const qint64 ulFloorBps = static_cast<qint64>(minUlMbps * kBytesPerMbit);

        // Judged as each result lands rather than in one pass at the end: it is
        // what feeds `progress` on a stage that can take minutes, and what lets
        // the "as soon as known" reject timing file a server while the rest are
        // still being measured. The final lists below are still built from one
        // authoritative pass over every candidate, so a verdict reached here and a
        // verdict in the report can never disagree.
        auto sweep = std::make_shared<SweepState>();
        const int total = candidates.size();

        // Answers the one question for one profile, or an empty string for "keep".
        //
        // Only ever asked about a profile this sweep reported back (onResult
        // fires after a real write, never for a stopped probe), so a zero here is
        // a measured zero - a test that finished without error having moved no
        // data - and not "never measured". Reading it as the latter passed
        // exactly the servers that carry nothing at all.
        const auto verdictFor = [minDlMbps, minUlMbps, dlFloorBps, ulFloorBps](const int profileID) -> QString {
            const auto profile = dataManager->profilesRepo->GetProfile(profileID);
            // Gone from under us - a run filing as it goes may already have
            // deleted it. Nothing to judge and nothing to file.
            if (profile == nullptr) return {};

            if (minDlMbps > 0) {
                if (profile->dl_bps == kSpeedFailed) return QObject::tr("speed test failed");
                if (profile->dl_bps < dlFloorBps) {
                    return QObject::tr("download %1 Mbps below the %2 Mbps floor")
                        .arg(formatMbps(toMbps(profile->dl_bps)))
                        .arg(minDlMbps);
                }
            }
            if (minUlMbps > 0) {
                if (profile->ul_bps == kSpeedFailed) return QObject::tr("speed test failed");
                if (profile->ul_bps < ulFloorBps) {
                    return QObject::tr("upload %1 Mbps below the %2 Mbps floor")
                        .arg(formatMbps(toMbps(profile->ul_bps)))
                        .arg(minUlMbps);
                }
            }
            return {};
        };

        const auto progress = ctx.progress;
        const auto onRejected = ctx.onRejected;
        const auto onItemVerdict = ctx.onItemVerdict;
        QSemaphore finished;
        ctx.testRunner->runSpeedTests(
            candidates, opts, [&finished] { finished.release(); },
            [sweep, progress, onRejected, onItemVerdict, verdictFor, total](const int profileID) {
                int reported = 0;
                {
                    QMutexLocker lock(&sweep->mutex);
                    if (sweep->decided.contains(profileID)) return;
                    sweep->decided.insert(profileID);
                    reported = ++sweep->done;
                }
                if (progress) progress(reported, total);
                if (!onRejected && !onItemVerdict) return;
                const auto reason = verdictFor(profileID);
                if (reason.isEmpty()) {
                    if (onItemVerdict) onItemVerdict(profileID, true, {});
                } else {
                    if (onRejected) onRejected(profileID, reason);
                    if (onItemVerdict) onItemVerdict(profileID, false, reason);
                }
            });
        // The sweep runs on threads of its own; waiting here is what keeps the
        // stages sequential, as in every other stage.
        finished.acquire();

        // Only what this sweep actually wrote is judged. The sweep never resets
        // the numbers, and it leaves a profile untouched when it is stopped
        // before reaching it, when the probe is cancelled, or when the RPC fails
        // - so the row of such a profile still holds whatever an earlier run
        // measured, and comparing last week's rate with today's floor would
        // reject a server nobody measured today. `onResult` fires exactly once
        // per profile written, after the write, which makes `decided` the record
        // of what was measured now.
        QSet<int> measured;
        {
            QMutexLocker lock(&sweep->mutex);
            measured = sweep->decided;
        }
        int unmeasured = 0;
        for (const int profileID : candidates) {
            if (!measured.contains(profileID)) {
                ++unmeasured;
                result.undecided.insert(profileID);
                result.keep.append(profileID);
                continue;
            }
            const auto reason = verdictFor(profileID);
            if (reason.isEmpty()) {
                result.keep.append(profileID);
                continue;
            }
            result.Reject(profileID, reason);
        }

        QStringList notes{estimate};
        if (plan.escalatedForUpload) {
            notes << QObject::tr("an upload floor was set, and a plain download cannot measure "
                                 "upload, so the run used speedtest.net for both directions "
                                 "instead of judging on download alone");
        }
        if (unmeasured > 0) {
            notes << QObject::tr("%1 profiles were not measured (the sweep was stopped or a probe "
                                 "failed to run) and were kept")
                         .arg(unmeasured);
        }
        result.note = notes.join(QStringLiteral("\n"));
        return result;
    }
} // namespace Configs
