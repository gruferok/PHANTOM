#include "include/ui/mainWindow/TestRunner.h"

#include "include/ui/mainwindow.h"

#include "include/api/RPC.h"
#include "include/configs/generate.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/TestCheckpointsRepo.h"
#include "include/testing/pipeline/TestCheckpoint.h"
#include "include/stats/traffic/TrafficStatsManager.hpp"

#include <QDateTime>
#include <QSemaphore>
#include <QThread>
#include <QThreadPool>

#include <utility>

using namespace API;

namespace {
    // A batch shares one core instance, so this bounds config size, not concurrency.
    constexpr int kTestBatchSize = 100;
    constexpr int kLatencyPollIntervalMs = 200;
    constexpr int kSpeedPollIntervalMs = 100;

    // An auto selector has no server of its own: whichever member answers changes
    // minute to minute, so a stored result would be noise on that row.
    QList<int> withoutAutoSelectors(const QList<int>& profileIDs) {
        const auto selectors = Configs::dataManager->profilesRepo->GetProfileIdsByType("autoselector");
        if (selectors.isEmpty()) return profileIDs;
        const QSet<int> skip(selectors.begin(), selectors.end());
        QList<int> filtered;
        filtered.reserve(profileIDs.size());
        for (int id : profileIDs) {
            if (!skip.contains(id)) filtered << id;
        }
        return filtered;
    }

    // A cancelled probe is not a verdict on the profile; the row keeps its state.
    bool isTestAborted(const QString& error) {
        return error.contains("test aborted") || error.contains("context canceled");
    }

    // An empty tag map means a single-profile box, so the result must be `fallback`.
    int resolveEntID(const QMap<QString, int>& tag2entID, const std::string& tag, int fallback) {
        if (tag2entID.isEmpty()) return fallback;
        return tag2entID.value(QString::fromStdString(tag), -1);
    }

    // Target is deduced, not named: access control applies to naming a private type.
    template <typename Req, typename Target>
    void fillCommonTestReq(Req& req, const Target& target) {
        for (const auto& tag : target.outboundTags) req.outbound_tags.push_back(tag.toStdString());
        req.config = target.coreConfig.toStdString();
        req.use_default_outbound = target.useDefaultOutbound;
        req.xray_config = target.xrayConfig.toStdString();
        req.need_xray = !target.xrayConfig.isEmpty();
        for (const auto& xc : target.xrayFullConfigs) req.xray_full_configs.push_back(xc.toStdString());
    }

    // Drains partial results while a test RPC blocks. Stopping does not join: the
    // poll may itself sit in a 30s RPC, and the batch driver must not stall on it.
    class ResultPoller {
    public:
        ResultPoller(std::function<void()> tick, int intervalMs)
            : stop_(std::make_shared<std::atomic<bool>>(false)) {
            runOnNewThread([stop = stop_, tick = std::move(tick), intervalMs] {
                while (!stop->load()) {
                    QThread::msleep(intervalMs);
                    if (stop->load()) break;
                    tick();
                }
            });
        }

        ~ResultPoller() { stop_->store(true); }

        ResultPoller(const ResultPoller&) = delete;
        ResultPoller& operator=(const ResultPoller&) = delete;

    private:
        std::shared_ptr<std::atomic<bool>> stop_;
    };

    // v2: one per-profile callback, delivered at most once per profile per sweep.
    //
    // The probes run on the thread pool and the pollers on threads of their own,
    // and the core's result buffer hands the same result to a poller and to the
    // final pass of the same batch. One instance of this, created once per sweep
    // and shared by every probe and every poller of that sweep, is what turns all
    // of that into one call per profile.
    class ResultSink {
    public:
        explicit ResultSink(std::function<void(int)> fn) : fn_(std::move(fn)) {}

        void operator()(const int profileID) {
            if (!fn_) return;
            {
                QMutexLocker lock(&mu_);
                if (seen_.contains(profileID)) return;
                seen_.insert(profileID);
            }
            fn_(profileID);
        }

    private:
        QMutex mu_;
        QSet<int> seen_;
        std::function<void(int)> fn_;
    };

    // Wraps a caller's callback into something copyable into every probe lambda.
    // An empty callback yields an empty function, so nothing is allocated and the
    // probes' `if (onResult)` checks stay meaningful.
    std::function<void(int)> makeSink(const std::function<void(int)>& fn) {
        if (!fn) return {};
        auto sink = std::make_shared<ResultSink>(fn);
        return [sink](const int profileID) { (*sink)(profileID); };
    }
}

bool TestRunner::isRunning() {
    if (!session_.tryLock()) return true;
    session_.unlock();
    return false;
}

bool TestRunner::requestPause() {
    if (!isRunning()) return false;
    pauseRequested_.store(true);
    return true;
}

bool TestRunner::requestResume() {
    if (!isRunning()) return false;
    {
        QMutexLocker lock(&pauseMu_);
        pauseRequested_.store(false);
    }
    pauseCond_.wakeAll();
    return true;
}

void TestRunner::waitIfPaused() {
    if (!pauseRequested_.load()) return;
    QMutexLocker lock(&pauseMu_);
    while (pauseRequested_.load() && !stopRequested_.load()) {
        pauseCond_.wait(&pauseMu_, 100);
    }
}

void TestRunner::stop() {
    {
        QMutexLocker lock(&pauseMu_);
        stopRequested_.store(true);
        pauseRequested_.store(false);
    }
    pauseCond_.wakeAll();
    bool ok;
    defaultClient->StopTests(&ok);

    if (!ok) {
        MW_show_log(MainWindow::tr("Failed to stop tests"));
    }
}

QString TestRunner::contextName(int entID) const {
    if (entID != -1) {
        if (auto e = Configs::dataManager->profilesRepo->GetProfile(entID)) return e->outbound->DisplayTypeAndName();
    }
    return MainWindow::tr("a tested profile");
}

void TestRunner::applyUrlResult(const std::shared_ptr<Configs::Profile>& ent, const libcore::URLTestResp& res) {
    const auto error = QString::fromStdString(res.error.value());
    if (error.isEmpty()) {
        ent->SetLatency(res.latency_ms.value());
    } else if (isTestAborted(error)) {
        ent->SetLatency(0);
    } else {
        ent->SetLatency(-1);
        MW_show_log(MainWindow::tr("[%1] test error: %2").arg(ent->outbound->DisplayTypeAndName(), error));
    }
    Configs::dataManager->profilesRepo->Save(ent);
}

void TestRunner::applyIpResult(const std::shared_ptr<Configs::Profile>& ent, const libcore::IPTestRes& res) {
    const auto error = QString::fromStdString(res.error.value());
    if (error.isEmpty()) {
        ent->ip_out = QString::fromStdString(res.ip.value());
        ent->test_country = QString::fromStdString(res.country_code.value());
    } else {
        if (!isTestAborted(error)) {
            MW_show_log(MainWindow::tr("[%1] IP test error: %2").arg(ent->outbound->DisplayTypeAndName(), error));
        }
        ent->ip_out.clear();
        ent->test_country.clear();
    }
    Configs::dataManager->profilesRepo->Save(ent);
}

void TestRunner::runUrlProbe(const Target& target, const std::function<void(int)>& onResult) {
    waitIfPaused();
    if (stopRequested_.load()) {
        MW_show_log(MainWindow::tr("Profile test aborted"));
        return;
    }

    libcore::TestReq req;
    fillCommonTestReq(req, target);
    req.url = Configs::dataManager->settingsRepo->test_latency_url.toStdString();
    req.max_concurrency = Configs::dataManager->settingsRepo->test_concurrent;
    req.test_timeout_ms = Configs::dataManager->settingsRepo->url_test_timeout_ms;

    bool rpcOK = false;
    QString coreError;
    libcore::TestResp result;
    {
        // The core's buffer is global: a poll can take a sibling's results, reclaimed below.
        ResultPoller poller([this, gen = sessionGen_.load(), tag2entID = target.tag2entID, onResult] {
            if (sessionGen_.load() != gen) return;
            bool ok = false;
            const auto resp = defaultClient->QueryURLTest(&ok);
            if (!ok || resp.results.empty()) return;

            QList<int> updated;
            for (const auto& res : resp.results) {
                mw_->dataViewHtmlGenerator_.addTestProgress();
                mw_->UpdateDataView();
                const int entid = resolveEntID(tag2entID, res.outbound_tag.value(), -1);
                if (entid == -1) continue;
                auto ent = Configs::dataManager->profilesRepo->GetProfile(entid);
                if (ent == nullptr) continue;
                applyUrlResult(ent, res);
                // v2: after the write, so a consumer reading the profile back
                // sees the verdict this call is telling it about.
                if (onResult) onResult(entid);
                updated << entid;
            }
            if (updated.isEmpty()) return;
            mw_->UpdateDataView(true);
            runOnUiThread([=, this] { mw_->refresh_proxy_list(updated); });
        }, kLatencyPollIntervalMs);

        result = defaultClient->Test(&rpcOK, req, &coreError);
    }

    if (!rpcOK || result.results.empty()) {
        // A failed Test RPC yields no per-result errors, so inspect it here for the
        // geo-asset prompt - the same flow profile start uses.
        if (!rpcOK) mw_->handleXrayGeoAssetError(coreError, contextName(target.entID));
        return;
    }

    for (const auto& res : result.results) {
        const int entid = resolveEntID(target.tag2entID, res.outbound_tag.value(), target.entID);
        if (entid == -1) {
            MW_show_log(MainWindow::tr("Something is very wrong, the subject ent cannot be found!"));
            continue;
        }
        auto ent = Configs::dataManager->profilesRepo->GetProfile(entid);
        // v2: silently skipped rather than reported. A pipeline run filing as it
        // goes deletes rejected profiles while the sweep that rejected them is
        // still finishing, so a missing row here is the expected outcome of a
        // feature - not the corrupted database the old message claimed.
        if (ent == nullptr) continue;
        applyUrlResult(ent, res);
        if (onResult) onResult(entid);
    }
}

void TestRunner::runIpProbe(const Target& target) {
    waitIfPaused();
    if (stopRequested_.load()) {
        MW_show_log(MainWindow::tr("Profile test aborted"));
        return;
    }

    libcore::IPTestRequest req;
    fillCommonTestReq(req, target);
    req.max_concurrency = Configs::dataManager->settingsRepo->test_concurrent;
    req.test_timeout_ms = Configs::dataManager->settingsRepo->url_test_timeout_ms;

    bool rpcOK = false;
    QString coreError;
    libcore::IPTestResp result;
    {
        ResultPoller poller([this, gen = sessionGen_.load(), tag2entID = target.tag2entID] {
            if (sessionGen_.load() != gen) return;
            bool ok = false;
            const auto resp = defaultClient->QueryIPTest(&ok);
            if (!ok || resp.results.empty()) return;

            QList<int> updated;
            for (const auto& res : resp.results) {
                mw_->dataViewHtmlGenerator_.addTestProgress();
                mw_->UpdateDataView();
                const int entid = resolveEntID(tag2entID, res.outbound_tag.value(), -1);
                if (entid == -1) continue;
                auto ent = Configs::dataManager->profilesRepo->GetProfile(entid);
                if (ent == nullptr) continue;
                applyIpResult(ent, res);
                updated << entid;
            }
            if (updated.isEmpty()) return;
            mw_->UpdateDataView(true);
            runOnUiThread([=, this] { mw_->refresh_proxy_list(updated); });
        }, kLatencyPollIntervalMs);

        result = defaultClient->IPTest(&rpcOK, req, &coreError);
    }

    if (!rpcOK || result.results.empty()) {
        // Detect missing Xray geo assets from a failed IPTest RPC (see runUrlProbe).
        if (!rpcOK) mw_->handleXrayGeoAssetError(coreError, contextName(target.entID));
        return;
    }

    for (const auto& res : result.results) {
        const int entid = resolveEntID(target.tag2entID, res.outbound_tag.value(), target.entID);
        if (entid == -1) {
            MW_show_log(MainWindow::tr("Something is very wrong, the subject ent cannot be found!"));
            continue;
        }
        auto ent = Configs::dataManager->profilesRepo->GetProfile(entid);
        if (ent == nullptr) {
            MW_show_log(MainWindow::tr("Profile manager data is corrupted, try again."));
            continue;
        }
        applyIpResult(ent, res);
    }
}

void TestRunner::runUrlTests(const QList<int>& profileIDs, const std::function<void()>& onFinished,
                             const std::function<void(int)>& onResult,
                             int checkpointGroupId, bool resumeCheckpoint) {
    runLatencyGroup(LatencyKind::Url, profileIDs, onFinished, onResult, checkpointGroupId, resumeCheckpoint);
}

void TestRunner::runIpTests(const QList<int>& profileIDs) {
    runLatencyGroup(LatencyKind::Ip, profileIDs, {});
}

bool TestRunner::probeTargetOnce(const Target& target, int* latencyMs, QString* error) {
    libcore::TestReq req;
    fillCommonTestReq(req, target);
    req.url = Configs::dataManager->settingsRepo->test_latency_url.toStdString();
    // One subject, so anything above one is concurrency nobody can use.
    req.max_concurrency = 1;
    req.test_timeout_ms = Configs::dataManager->settingsRepo->url_test_timeout_ms;

    bool rpcOK = false;
    QString coreError;
    const auto result = defaultClient->Test(&rpcOK, req, &coreError);
    if (!rpcOK) {
        // Same prompt the ordinary sweeps raise: the usual reason a Test RPC fails
        // outright is a missing Xray geo asset, and it is not obvious from the
        // dialog.
        mw_->handleXrayGeoAssetError(coreError, MainWindow::tr("a chain"));
        *error = coreError.isEmpty() ? MainWindow::tr("the test call failed") : coreError;
        return false;
    }
    if (result.results.empty()) {
        *error = stopRequested_.load() ? MainWindow::tr("the test was stopped")
                                       : MainWindow::tr("the core returned no result for the chain");
        return false;
    }

    const auto& res = result.results.front();
    const auto probeError = QString::fromStdString(res.error.value());
    // URLTestResp has no `cancelled` field (only SpeedTestResult does); the core
    // reports a stop through the error text, which isTestAborted() recognises.
    if (isTestAborted(probeError)) {
        *error = MainWindow::tr("the test was stopped");
        return false;
    }
    if (!probeError.isEmpty()) {
        *error = probeError;
        return false;
    }
    *latencyMs = res.latency_ms.value();
    if (*latencyMs <= 0) {
        *error = MainWindow::tr("the chain answered nothing");
        return false;
    }
    return true;
}

void TestRunner::runChainProbe(const QList<int>& hopIDs,
                               const std::function<void(const ChainProbeResult&)>& done) {
    // Always on the UI thread, so a caller may touch widgets from it without
    // knowing which thread the probe finished on.
    const auto reply = [done](const ChainProbeResult& result) {
        if (!done) return;
        runOnUiThread([done, result] { done(result); });
    };

    if (hopIDs.isEmpty()) {
        ChainProbeResult result;
        result.error = MainWindow::tr("the chain is empty");
        reply(result);
        return;
    }
    if (chainProbeRunning_.exchange(true)) {
        ChainProbeResult result;
        result.error = MainWindow::tr("another check is already running");
        reply(result);
        return;
    }
    if (!session_.tryLock()) {
        chainProbeRunning_.store(false);
        ChainProbeResult result;
        result.error = MainWindow::tr("a profile test is running, so the core is busy; try again when it ends");
        reply(result);
        return;
    }
    sessionGen_.fetch_add(1);

    runOnNewThread([this, hopIDs, reply] {
        stopRequested_.store(false);

        ChainProbeResult out;
        // An extra core is a local process listening on 127.0.0.1, and a custom
        // Xray full config is a box of its own: neither can be folded into the
        // shared test box, so the ordinary chain test path skips them. Said here,
        // where it can be translated, instead of surfacing as "nothing to test".
        bool unprobeable = false;
        for (const int hopID : hopIDs) {
            const auto hop = Configs::dataManager->profilesRepo->GetProfile(hopID);
            if (hop == nullptr || hop->outbound == nullptr) {
                out.error = MainWindow::tr("a hop of this chain no longer exists");
                reply(out);
                chainProbeRunning_.store(false);
                session_.unlock();
                return;
            }
            if (hop->outbound->IsExtraCore() || hop->outbound->IsXrayFullConfig()) {
                unprobeable = true;
                break;
            }
        }
        if (unprobeable) {
            out.error = MainWindow::tr("a chain with an extra core or a custom Xray full config cannot be "
                           "checked on its own; start it to find out whether it works");
        } else {
            const auto build = Configs::BuildChainTestConfig(hopIDs);
            if (build == nullptr) {
                out.error = MainWindow::tr("the chain could not be built");
            } else if (!build->error.isEmpty()) {
                out.error = build->error;
            } else if (build->outboundTags.isEmpty()) {
                out.error = MainWindow::tr("the chain could not be built, so there was nothing to check");
            } else {
                Target target;
                target.coreConfig = QJsonObject2QString(build->coreConfig, false);
                target.xrayConfig = build->isXrayNeeded ? QJsonObject2QString(build->xrayConfig, false) : "";
                target.xrayFullConfigs = build->xrayFullConfigs;
                target.outboundTags = build->outboundTags;
                target.tag2entID = build->tag2entID;
                target.entID = -1;
                QString probeError;
                int latency = 0;
                if (probeTargetOnce(target, &latency, &probeError)) {
                    out.ran = true;
                    out.latencyMs = latency;
                } else {
                    out.error = probeError;
                }
            }
        }

        if (out.ran) {
            MW_show_log(MainWindow::tr("Chain check: answered in %1 ms.").arg(out.latencyMs));
        } else {
            MW_show_log(MainWindow::tr("Chain check failed: %1").arg(out.error));
        }
        chainProbeRunning_.store(false);
        session_.unlock();
        reply(out);
    });
}

void TestRunner::runLatencyGroup(LatencyKind kind, const QList<int>& requestedIDs,
                                 const std::function<void()>& onFinished,
                                 const std::function<void(int)>& onResult,
                                 int checkpointGroupId, bool resumeCheckpoint) {
    const bool isUrl = kind == LatencyKind::Url;
    const auto panelKind = isUrl ? DataViewHtmlGenerator::LatencyTestPanelState::Kind::Url
                                 : DataViewHtmlGenerator::LatencyTestPanelState::Kind::Ip;
    // Must fire on every exit path — a caller may be blocked on it.
    const auto finish = [onFinished] { if (onFinished) onFinished(); };

    const auto profileIDs = withoutAutoSelectors(requestedIDs);
    if (profileIDs.isEmpty()) {
        finish();
        return;
    }
    if (!session_.tryLock()) {
        MessageBoxWarning(software_name, isUrl
            ? MainWindow::tr("The last url test did not exit completely, please wait. If it persists, please restart the program.")
            : MainWindow::tr("The last test did not exit completely, please wait. If it persists, please restart the program."));
        finish();
        return;
    }
    sessionGen_.fetch_add(1);

    // v2: one sink for the whole sweep, so a profile is reported once however
    // many batches and pollers touch it.
    const auto sink = makeSink(onResult);

    runOnNewThread([this, profileIDs, panelKind, isUrl, finish, sink, checkpointGroupId, resumeCheckpoint]() {
        stopRequested_.store(false);
        pauseRequested_.store(false);

        QList<int> effectiveIDs = profileIDs;
        Configs::TestCheckpointRecord checkpoint;
        const bool persistCheckpoint = isUrl && checkpointGroupId >= 0 &&
                                       Configs::dataManager->testCheckpointsRepo != nullptr;
        if (persistCheckpoint) {
            std::vector<int> targets;
            targets.reserve(profileIDs.size());
            for (const int id : profileIDs) targets.push_back(id);
            checkpoint.groupId = checkpointGroupId;
            checkpoint.mode = "url";
            checkpoint.targetIds = targets;
            if (resumeCheckpoint) {
                const auto saved = Configs::dataManager->testCheckpointsRepo->Load(checkpointGroupId);
                if (saved.has_value() && saved->mode == "url") {
                    checkpoint.completedIds = saved->completedIds;
                    const auto remaining = Configs::ComputeRemainingIds(targets, checkpoint.completedIds);
                    effectiveIDs.clear();
                    effectiveIDs.reserve(static_cast<int>(remaining.size()));
                    for (const int id : remaining) effectiveIDs.append(id);
                    if (effectiveIDs.size() < profileIDs.size()) {
                        MW_show_log(MainWindow::tr("Resuming URL test: %1 of %2 profiles remaining.")
                                        .arg(effectiveIDs.size())
                                        .arg(profileIDs.size()));
                    }
                }
            }
        }

        mw_->dataViewHtmlGenerator_.seedLatencyTest(panelKind, effectiveIDs.size());
        mw_->UpdateDataView(true);

        auto runBatch = [this, isUrl, sink](const QList<std::shared_ptr<Configs::Profile>>& profileSlice, const QList<int>& ids) {
            auto buildObject = Configs::BuildTestConfig(profileSlice);
            if (!buildObject->error.isEmpty()) {
                MW_show_log(MainWindow::tr("Failed to build test config for batch: ") + buildObject->error);
                return;
            }

            // xray-full configs are folded into the single outboundTags test box
            // (their tags live in outboundTags), so they add no separate tests.
            const int testCount = buildObject->fullConfigs.size() + (buildObject->outboundTags.empty() ? 0 : 1);
            if (testCount == 0) return;

            // Its own latch: reusing the session mutex left it unheld between batches.
            QSemaphore batchDone;
            const auto probe = [this, isUrl, sink, &batchDone](const Target& target) {
                mw_->parallelCoreCallPool->start([this, isUrl, target, sink, &batchDone] {
                    const QSemaphoreReleaser releaser(batchDone);
                    if (isUrl) runUrlProbe(target, sink);
                    else runIpProbe(target);
                });
            };

            for (const auto& entID : buildObject->fullConfigs.keys()) {
                Target target;
                target.coreConfig = buildObject->fullConfigs[entID];
                target.useDefaultOutbound = true;
                target.entID = entID;
                probe(target);
            }
            if (!buildObject->outboundTags.empty()) {
                Target target;
                target.coreConfig = QJsonObject2QString(buildObject->coreConfig, false);
                target.xrayConfig = buildObject->isXrayNeeded ? QJsonObject2QString(buildObject->xrayConfig, false) : "";
                target.xrayFullConfigs = buildObject->xrayFullConfigs;
                target.outboundTags = buildObject->outboundTags;
                target.tag2entID = buildObject->tag2entID;
                probe(target);
            }
            batchDone.acquire(testCount);

            MW_show_log(isUrl ? "URL test for batch done." : "IP test for batch done.");
            runOnUiThread([=, this] {
                mw_->refresh_proxy_list(ids);
            });
        };

        std::shared_ptr<Configs::Group> currentGroup;
        for (int i = 0; i < effectiveIDs.length(); i += kTestBatchSize) {
            waitIfPaused();
            if (stopRequested_.load()) break;
            const auto profileIDsSlice = effectiveIDs.mid(i, kTestBatchSize);
            auto profiles = Configs::dataManager->profilesRepo->GetProfileBatch(profileIDsSlice);
            if (isUrl && !currentGroup && !profiles.isEmpty()) {
                currentGroup = Configs::dataManager->groupsRepo->GetGroup(profiles[0]->gid);
            }
            runBatch(profiles, profileIDsSlice);
            if (persistCheckpoint && !stopRequested_.load()) {
                std::vector<int> doneSlice;
                doneSlice.reserve(profileIDsSlice.size());
                for (const int id : profileIDsSlice) doneSlice.push_back(id);
                Configs::AppendUniqueCompletedIds(checkpoint.completedIds, doneSlice);
                checkpoint.updatedAt = QDateTime::currentSecsSinceEpoch();
                Configs::dataManager->testCheckpointsRepo->Save(checkpoint);
            }
        }

        if (persistCheckpoint && !Configs::dataManager->settingsRepo->prepare_exit) {
            Configs::dataManager->testCheckpointsRepo->Clear(checkpointGroupId);
        }

        mw_->dataViewHtmlGenerator_.clearTestSections();
        mw_->UpdateDataView(true);
        session_.unlock();
        // Signalled with the session free so a waiter can start work of its own.
        finish();
        if (mw_ != nullptr) {
            runOnUiThread([this] { mw_->drain_scheduled_queue(); });
        }

        // Auto-clear prunes on latency, so it is a URL-test notion only.
        if (currentGroup != nullptr && currentGroup->auto_clear_unavailable) {
            MW_show_log("URL test finished, clearing unavailable profiles...");
            runOnUiThread([=, this] {
               mw_->clearUnavailableProfiles(false, profileIDs);
            });
        }
        MW_show_log(isUrl ? MainWindow::tr("URL test finished!") : MainWindow::tr("IP test finished!"));
    });
}

void TestRunner::runSpeedTests(const QList<int>& requestedIDs, bool testCurrent)
{
    // v2: the legacy entry point. Everything outside the pipeline measures what
    // the global settings say and has nothing to do when the sweep ends, so it
    // keeps the two-argument call it always had.
    SpeedTestOptions opts;
    opts.testCurrent = testCurrent;
    runSpeedTests(requestedIDs, opts, {}, {});
}

void TestRunner::runSpeedTests(const QList<int>& requestedIDs, const SpeedTestOptions& optsIn,
                               const std::function<void()>& onFinished,
                               const std::function<void(int)>& onResult)
{
    const bool testCurrent = optsIn.testCurrent;
    // Must fire on every exit path - a caller may be blocked on it.
    const auto finish = [onFinished] { if (onFinished) onFinished(); };

    // Resolved once, here, so the probe, the poller and the batching all read the
    // same numbers: -1/0/empty mean "whatever the settings say", and asking the
    // settings again in three places is how the three come to disagree.
    SpeedTestOptions opts = optsIn;
    if (opts.mode < 0) opts.mode = Configs::dataManager->settingsRepo->speed_test_mode;
    if (opts.timeoutMs <= 0) opts.timeoutMs = Configs::dataManager->settingsRepo->speed_test_timeout_ms;
    if (opts.simpleUrl.isEmpty()) opts.simpleUrl = Configs::dataManager->settingsRepo->simple_dl_url;

    // A live-connection test stays valid for a running selector: it measures
    // whichever member actually carries traffic.
    const auto profileIDs = testCurrent ? requestedIDs : withoutAutoSelectors(requestedIDs);
    if (profileIDs.isEmpty() && !testCurrent) {
        finish();
        return;
    }
    if (!session_.tryLock()) {
        MessageBoxWarning(software_name, MainWindow::tr("The last test did not finish completely, please wait. If it persists, please restart the program."));
        finish();
        return;
    }
    sessionGen_.fetch_add(1);

    testingCurrent_.store(testCurrent);

    const auto sink = makeSink(onResult);

    runOnNewThread([this, profileIDs, testCurrent, opts, finish, sink]() {
        stopRequested_.store(false);
        pauseRequested_.store(false);
        // Fresh per-tag byte baselines for this speed-test session.
        { QMutexLocker lk(&creditMu_); credited_.clear(); }

        QList<int> effectiveIDs = profileIDs;
        Configs::TestCheckpointRecord checkpoint;
        const bool persistCheckpoint = !testCurrent && opts.checkpointGroupId >= 0 &&
                                       Configs::dataManager->testCheckpointsRepo != nullptr;
        if (persistCheckpoint) {
            std::vector<int> targets;
            targets.reserve(profileIDs.size());
            for (const int id : profileIDs) targets.push_back(id);
            checkpoint.groupId = opts.checkpointGroupId;
            checkpoint.mode = "speed";
            checkpoint.targetIds = targets;
            if (opts.resumeCheckpoint) {
                const auto saved = Configs::dataManager->testCheckpointsRepo->Load(opts.checkpointGroupId);
                if (saved.has_value() && saved->mode == "speed") {
                    checkpoint.completedIds = saved->completedIds;
                    const auto remaining = Configs::ComputeRemainingIds(targets, checkpoint.completedIds);
                    effectiveIDs.clear();
                    effectiveIDs.reserve(static_cast<int>(remaining.size()));
                    for (const int id : remaining) effectiveIDs.append(id);
                    if (effectiveIDs.size() < profileIDs.size()) {
                        MW_show_log(MainWindow::tr("Resuming speed test: %1 of %2 profiles remaining.")
                                        .arg(effectiveIDs.size())
                                        .arg(profileIDs.size()));
                    }
                }
            }
        }

        if (!testCurrent)
        {
            mw_->dataViewHtmlGenerator_.seedSpeedTest(effectiveIDs.size());
            mw_->UpdateDataView(true);
            auto runBatch = [this, opts, sink](const QList<std::shared_ptr<Configs::Profile>>& profileSlice) {
                auto buildObject = Configs::BuildTestConfig(profileSlice);
                if (!buildObject->error.isEmpty()) {
                    MW_show_log(MainWindow::tr("Failed to build batch test config: ") + buildObject->error);
                    return;
                }

                for (const auto& entID : buildObject->fullConfigs.keys()) {
                    Target target;
                    target.coreConfig = buildObject->fullConfigs[entID];
                    target.useDefaultOutbound = true;
                    target.entID = entID;
                    runSpeedProbe(target, opts, sink);
                }

                if (!buildObject->outboundTags.empty()) {
                    Target target;
                    target.coreConfig = QJsonObject2QString(buildObject->coreConfig, false);
                    target.xrayConfig = buildObject->isXrayNeeded ? QJsonObject2QString(buildObject->xrayConfig, true) : "";
                    target.xrayFullConfigs = buildObject->xrayFullConfigs;
                    target.outboundTags = buildObject->outboundTags;
                    target.tag2entID = buildObject->tag2entID;
                    runSpeedProbe(target, opts, sink);
                }
            };
            // A speed test saturates the link, so only country probes batch.
            const int stepSize = opts.mode == Configs::TestConfig::COUNTRY ? kTestBatchSize : 1;
            for (int i = 0; i < effectiveIDs.length(); i += stepSize) {
                waitIfPaused();
                if (stopRequested_.load()) break;
                const auto profileIDsSlice = effectiveIDs.mid(i, stepSize);
                auto profiles = Configs::dataManager->profilesRepo->GetProfileBatch(profileIDsSlice);
                runBatch(profiles);
                if (persistCheckpoint && !stopRequested_.load()) {
                    std::vector<int> doneSlice;
                    doneSlice.reserve(profileIDsSlice.size());
                    for (const int id : profileIDsSlice) doneSlice.push_back(id);
                    Configs::AppendUniqueCompletedIds(checkpoint.completedIds, doneSlice);
                    checkpoint.updatedAt = QDateTime::currentSecsSinceEpoch();
                    Configs::dataManager->testCheckpointsRepo->Save(checkpoint);
                }
            }
            if (persistCheckpoint && !Configs::dataManager->settingsRepo->prepare_exit) {
                Configs::dataManager->testCheckpointsRepo->Clear(opts.checkpointGroupId);
            }
        } else
        {
            mw_->dataViewHtmlGenerator_.seedSpeedTest(1);
            Target target;
            target.testCurrent = true;
            runSpeedProbe(target, opts, sink);
            testingCurrent_.store(false);
        }
        mw_->dataViewHtmlGenerator_.clearTestSections();
        mw_->UpdateDataView(true);
        session_.unlock();
        // Signalled with the session free, like the latency sweep: a waiter that
        // goes straight on to another sweep must not find the lock still held.
        finish();
        runOnUiThread([=,this]{
            mw_->refresh_proxy_list(profileIDs);
            mw_->drain_scheduled_queue();
            MW_show_log(MainWindow::tr("Speedtest finished!"));
        });
    });
}

void TestRunner::creditTraffic(const std::shared_ptr<Configs::Profile>& profile, const QString& tag, qint64 curUp, qint64 curDown)
{
    if (profile == nullptr || tag.isEmpty()) return;
    if (Configs::dataManager->settingsRepo->disable_traffic_stats) return;
    QMutexLocker lk(&creditMu_);
    auto& base = credited_[tag];
    const qint64 dUp = curUp >= base.first ? curUp - base.first : curUp;
    const qint64 dDown = curDown >= base.second ? curDown - base.second : curDown;
    base = qMakePair(curUp, curDown);
    if (dUp <= 0 && dDown <= 0) return;

    Stats::trafficStatsManager->AddConfigDelta(profile->id, dUp, dDown);
    Stats::trafficStatsManager->AddAppDelta(Stats::SPEEDTEST_APP_NAME, "", dUp, dDown);

    profile->traffic_uplink += dUp;
    profile->traffic_downlink += dDown;
    Configs::dataManager->profilesRepo->SaveTraffic(profile);
}

void TestRunner::pollSpeedTest(const QMap<QString, int>& tag2entID, bool testCurrent)
{
    bool ok = false;
    const auto res = defaultClient->QueryCurrentSpeedTests(&ok);
    if (!ok || !res.is_running.value())
    {
        return;
    }
    const libcore::SpeedTestResult result = res.result.value();
    const auto tag = QString::fromStdString(result.outbound_tag.value());
    // value(tag, -1), not operator[]: a const QMap yields 0 for a missing key.
    auto profile = testCurrent ? mw_->running
                               : Configs::dataManager->profilesRepo->GetProfile(tag2entID.value(tag, -1));
    if (profile == nullptr)
    {
        return;
    }
    creditTraffic(profile, tag, result.ul_bytes.value(), result.dl_bytes.value());
    runOnUiThread([this, profile, result]
    {
        mw_->dataViewHtmlGenerator_.setSpeedtestProgress(profile->outbound->name, result);
        mw_->UpdateDataView();

        if (result.error.value().empty() && !result.cancelled.value())
        {
            const QString dlStr = QString::fromStdString(result.dl_speed.value());
            const QString ulStr = QString::fromStdString(result.ul_speed.value());
            if (!dlStr.isEmpty() && !dlStr.startsWith('-')) profile->dl_speed = dlStr;
            if (!ulStr.isEmpty() && !ulStr.startsWith('-')) profile->ul_speed = ulStr;
            if (profile->latency <= 0 && result.latency.value() > 0) profile->SetLatency(result.latency.value());
            if (!result.server_country.value().empty()) profile->test_country = CountryNameToCode(QString::fromStdString(result.server_country.value()));
            mw_->refresh_proxy_list({profile->id});
        }
    });
}

void TestRunner::pollCountryTest(const QMap<QString, int>& tag2entID, bool testCurrent)
{
    bool ok = false;
    const auto res = defaultClient->QueryCountryTestResults(&ok);
    if (!ok || res.results.empty())
    {
        return;
    }
    for (const auto& result : res.results)
    {
        mw_->dataViewHtmlGenerator_.addTestProgress();
        mw_->UpdateDataView();
        const auto tag = QString::fromStdString(result.outbound_tag.value());
        auto profile = testCurrent ? mw_->running
                                   : Configs::dataManager->profilesRepo->GetProfile(tag2entID.value(tag, -1));
        // One unknown tag must not drop the rest of the drained batch.
        if (profile == nullptr)
        {
            continue;
        }
        runOnUiThread([this, profile, result]
        {
            if (result.error.value().empty() && !result.cancelled.value())
            {
                if (profile->latency <= 0 && result.latency.value() > 0) profile->SetLatency(result.latency.value());
                if (!result.server_country.value().empty()) profile->test_country = CountryNameToCode(QString::fromStdString(result.server_country.value()));
                mw_->refresh_proxy_list({profile->id});
            }
        });
    }
    mw_->UpdateDataView(true);
}

void TestRunner::runSpeedProbe(const Target& target, const SpeedTestOptions& opts,
                               const std::function<void(int)>& onResult)
{
    waitIfPaused();
    if (stopRequested_.load()) {
        MW_show_log(MainWindow::tr("Profile speed test aborted"));
        return;
    }

    // v2: from the options, already resolved against the settings by the caller.
    const auto speedtestConf = opts.mode;
    libcore::SpeedTestRequest req;
    fillCommonTestReq(req, target);
    req.test_download = speedtestConf == Configs::TestConfig::FULL || speedtestConf == Configs::TestConfig::DL;
    req.test_upload = speedtestConf == Configs::TestConfig::FULL || speedtestConf == Configs::TestConfig::UL;
    req.simple_download = speedtestConf == Configs::TestConfig::SIMPLEDL;
    req.simple_download_addr = opts.simpleUrl.toStdString();
    req.test_current = target.testCurrent;
    req.timeout_ms = opts.timeoutMs;
    req.only_country = speedtestConf == Configs::TestConfig::COUNTRY;
    req.country_concurrency = Configs::dataManager->settingsRepo->test_concurrent;

    // A country sweep ticks per landed result instead; see pollCountryTest.
    if (speedtestConf != Configs::TestConfig::COUNTRY) {
        mw_->dataViewHtmlGenerator_.addTestProgress();
        mw_->UpdateDataView();
    }

    const int contextID = target.testCurrent ? (mw_->running ? mw_->running->id : -1) : target.entID;

    bool rpcOK = false;
    QString coreError;
    libcore::SpeedTestResponse result;
    {
        ResultPoller poller([this, gen = sessionGen_.load(), tag2entID = target.tag2entID, testCurrent = target.testCurrent, speedtestConf] {
            if (sessionGen_.load() != gen) return;
            if (speedtestConf == Configs::TestConfig::COUNTRY) pollCountryTest(tag2entID, testCurrent);
            else pollSpeedTest(tag2entID, testCurrent);
        }, kSpeedPollIntervalMs);

        result = defaultClient->SpeedTest(&rpcOK, req, &coreError);
    }

    if (!rpcOK || result.results.empty()) {
        // Detect missing Xray geo assets from a failed SpeedTest RPC (see runUrlProbe).
        if (!rpcOK) mw_->handleXrayGeoAssetError(coreError, contextName(contextID));
        return;
    }

    for (const auto& res : result.results) {
        // An xray-full config is its own box with no tag map, so it must be entID.
        const int entid = target.testCurrent
                              ? (mw_->running ? mw_->running->id : -1)
                              : resolveEntID(target.tag2entID, res.outbound_tag.value(), target.entID);
        if (entid == -1) {
            MW_show_log(MainWindow::tr("Something is very wrong, the subject ent cannot be found!"));
            continue;
        }

        auto ent = Configs::dataManager->profilesRepo->GetProfile(entid);
        // v2: silently skipped, for the same reason as in runUrlProbe - a run
        // filing as it goes may have deleted the row already.
        if (ent == nullptr) continue;

        creditTraffic(ent, QString::fromStdString(res.outbound_tag.value()),
                      res.ul_bytes.value(), res.dl_bytes.value());

        if (res.cancelled.value()) continue;

        const auto error = QString::fromStdString(res.error.value());
        if (error.isEmpty()) {
            const QString dlStr = QString::fromStdString(res.dl_speed.value());
            const QString ulStr = QString::fromStdString(res.ul_speed.value());
            ent->dl_speed = dlStr.startsWith('-') ? QString() : dlStr;
            ent->ul_speed = ulStr.startsWith('-') ? QString() : ulStr;
            // v2: the numbers behind those strings. A mode that measured only one
            // direction leaves the other at 0 ("not measured"), which is what the
            // speed floor reads as "nothing to judge". Guard negative sentinels.
            ent->dl_bps = (req.test_download || req.simple_download) ? std::max<qint64>(0, res.dl_bps.value()) : 0;
            ent->ul_bps = req.test_upload ? std::max<qint64>(0, res.ul_bps.value()) : 0;
            if (ent->latency <= 0 && res.latency.value() > 0) ent->SetLatency(res.latency.value());
            if (!res.server_country.value().empty()) ent->test_country = CountryNameToCode(QString::fromStdString(res.server_country.value()));
        } else if (isTestAborted(error)) {
            // v2: a probe cut short by Stop is no verdict, as with applyUrlResult:
            // the numbers go back to "never measured" rather than "failed", and
            // the row keeps its strings. Not reported to onResult either - the
            // speed floor must not read a stop as a measurement.
            ent->dl_bps = 0;
            ent->ul_bps = 0;
            Configs::dataManager->profilesRepo->Save(ent);
            continue;
        } else {
            ent->dl_speed = "N/A";
            ent->ul_speed = "N/A";
            // v2: -1 is "the test ran and failed", as distinct from 0's "never
            // measured". The speed floor rejects the first and passes the second.
            ent->dl_bps = -1;
            ent->ul_bps = -1;
            ent->SetLatency(-1);
            ent->test_country = "";
            MW_show_log(MainWindow::tr("[%1] speed test error: %2").arg(ent->outbound->DisplayTypeAndName(), error));
        }
        Configs::dataManager->profilesRepo->Save(ent);
        // v2: after the write, so a stage reading the profile back sees the rate
        // this call is reporting.
        if (onResult) onResult(entid);
    }
}
