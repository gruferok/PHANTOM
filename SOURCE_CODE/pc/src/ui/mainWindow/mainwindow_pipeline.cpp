#include "include/ui/mainwindow.h"

#include "include/configs/pool/PoolUpdater.h"
#include "include/database/GroupsRepo.h"
#include "include/database/entities/Group.h"
#include "include/database/PipelinePlansRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/TestCheckpointsRepo.h"
#include "include/testing/SchedulePolicy.h"
#include "include/global/Configs.hpp"
#include "include/testing/ServiceWatchdog.h"
#include "include/testing/pipeline/PipelineRunner.h"
#include "include/ui/mainWindow/TestRunner.h"
#include "include/ui/phantom/DialogPipelineReport.h"
#include "include/ui/phantom/DialogServiceChecks.h"
#include "include/ui/phantom/DialogSubIdentities.h"
#include "include/ui/phantom/DialogTestPlans.h"

#include <QDateTime>

namespace {
    // Guards against a second run being started while one is in flight. A
    // pipeline moves profiles between groups, and two of them interleaving
    // would file the same profile twice.
    std::atomic<bool> pipelineRunning = false;

    // Set from the UI thread, polled by the runner between stages and by every
    // stage between profiles. Cleared when a run starts, so a stop that arrives
    // after the run already ended does not cancel the next one.
    std::atomic<bool> pipelineStop = false;
    std::atomic<bool> pipelinePaused = false;
} // namespace

bool MainWindow::pipeline_is_running() { return pipelineRunning.load(); }
bool MainWindow::pipeline_is_paused() { return pipelinePaused.load(); }

bool MainWindow::pipeline_request_stop() {
    if (!pipelineRunning.load()) return false;
    pipelineStop.store(true);
    pipelinePaused.store(false);
    // Stage loops poll the flag, but a URL/speed sweep (including reference
    // preflight) also needs its own cancellation or Stop waits for the whole
    // network timeout before the flag is observed.
    if (testRunner != nullptr) testRunner->stop();
    return true;
}

bool MainWindow::pipeline_request_pause() {
    if (!pipelineRunning.load()) return false;
    pipelinePaused.store(true);
    if (testRunner != nullptr) testRunner->requestPause();
    return true;
}

bool MainWindow::pipeline_request_resume() {
    if (!pipelineRunning.load()) return false;
    pipelinePaused.store(false);
    if (testRunner != nullptr) testRunner->requestResume();
    return true;
}

void MainWindow::on_menu_run_pipeline_triggered() {
    run_pipeline_for(Configs::dataManager->groupsRepo->CurrentGroup());
}

void MainWindow::run_pipeline_for(const std::shared_ptr<Configs::Group> &group) {
    if (group == nullptr) return;

    if (testRunner->isRunning()) {
        MessageBoxWarning(software_name, tr("A test is already running. Wait for it to finish."));
        return;
    }
    // Backlog item 5: the pool refresh was the one long operation this guard did
    // not look at, though check_group_rechecks and service_watchdog_tick both do.
    // A run started during a refresh has the two of them moving the same profiles
    // between the same groups.
    if (pool_is_running()) {
        MessageBoxWarning(software_name,
                          tr("The pool is being refreshed. Wait for it to finish: a run started now "
                             "would move the same profiles the refresh is moving."));
        return;
    }
    bool expected = false;
    if (!pipelineRunning.compare_exchange_strong(expected, true)) {
        MessageBoxWarning(software_name, tr("A pipeline run is already in progress."));
        return;
    }

    const auto plan = Configs::dataManager->pipelinePlansRepo->GetPlanOrDefault(group->pipeline_plan_id);
    if (plan == nullptr) {
        pipelineRunning = false;
        MessageBoxWarning(software_name, tr("No test plan is available."));
        return;
    }

    if (group->reference_profile_id < 0) {
        // Not fatal: without a reference the chained-retry stage simply has
        // nothing to route through, and the rest of the plan still means
        // something. Saying so beats silently doing less than expected.
        MW_show_log(tr("[pipeline] No reference server is set for \"%1\"; chained retry will be skipped.")
                        .arg(group->name));
    }

    pipelineStop = false;
    pipelinePaused = false;
    MW_show_log(tr("[pipeline] Starting \"%1\" on \"%2\".").arg(plan->name, group->name));

    dataViewHtmlGenerator_.seedPipeline(group->name);
    UpdateDataView(true);

    runOnNewThread([this, group, plan] {
        // The "a pipeline run is in progress" flag must come down whatever
        // happens below: a run whose worker blows up halfway through would
        // otherwise leave it standing, and every later run would be met with
        // "already in progress" until the app is restarted. A destructor is the
        // one way to guarantee that on every path out of this lambda.
        struct FlagDown {
            std::atomic<bool> &flag;
            ~FlagDown() { flag = false; }
        } flagDown{pipelineRunning};

        Configs::PipelineRunner runner(testRunner.get());

        // Drawn from the worker thread, like the test panels: the generator
        // guards its own state, and the view polls it. A run of thousands
        // otherwise shows nothing between the ping stages, which are the only
        // ones TestRunner draws for itself.
        Configs::PipelineProgress progress;
        // Each one asks for a redraw of its own. The generator only holds state;
        // the view is repainted by whoever changed it. Without this the panel
        // updates solely while TestRunner happens to be repainting for its own
        // reasons - so it freezes on the last ping frame and, worse, never
        // disappears when the run ends.
        progress.stageStarted = [this](int index, int count, const QString& name, int total) {
            dataViewHtmlGenerator_.setPipelineStage(index, count, name, total);
            UpdateDataView(true);
        };
        progress.advanced = [this](int done, int total) {
            dataViewHtmlGenerator_.setPipelineProgress(done, total);
            UpdateDataView();
        };
        progress.markersChanged = [this, group] {
            // Called on the pipeline worker after a committed marker batch. If
            // this group has a live marker sort selected, keep that ordering in
            // effect as new results arrive instead of only redrawing the cells.
            if (!group->marker_sort_by.isEmpty()) {
                GroupSortAction action;
                action.method = GroupSortMethod::ByTestMarker;
                action.marker_id = group->marker_sort_by;
                if (group->SortProfiles(action)) Configs::dataManager->groupsRepo->Save(group);
            }
            // The worker may have changed row order, so allow the model to
            // replace its id list; a plain dataChanged would repaint the old order.
            runOnUiThread([this] { refresh_proxy_list({}, true); });
        };
        progress.finished = [this] {
            dataViewHtmlGenerator_.clearPipeline();
            // Forced: the throttle would otherwise swallow the one repaint that
            // takes the panel off the screen.
            UpdateDataView(true);
        };

        auto report = runner.Run(
            group, plan,
            [](const QString& line) { MW_show_log("[pipeline] " + line); },
            [] { return pipelineStop.load(); }, progress,
            [] { return pipelinePaused.load(); });

        // A run is what decides which servers are alive, so the per-source
        // figures are stale until it has finished. Done here, on the worker
        // thread, because it is a handful of queries over the listing table and
        // the UI thread has a report to draw.
        Configs::PoolUpdater::RefreshSourceStats();
        pipelineRunning.store(false);

        runOnUiThread([this, report] {
            refresh_groups();
            refresh_proxy_list();
            auto* dialog = new DialogPipelineReport(report, this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->show();
            drain_scheduled_queue();
        });
    });
}

void MainWindow::check_group_rechecks() {
    const auto nowDt = QDateTime::currentDateTime();
    const qint64 now = nowDt.toSecsSinceEpoch();
    const bool busy = pipeline_is_running() || pool_is_running() || testRunner->isRunning() ||
                      Configs::dataManager->settingsRepo->prepare_exit;

    for (const int gid : Configs::dataManager->groupsRepo->GetAllGroupIds()) {
        auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
        if (group == nullptr || group->recheck_minutes <= 0) continue;
        const auto lastDt = QDateTime::fromSecsSinceEpoch(group->recheck_last);
        if (!Configs::IsScheduleDue(group->recheck_minutes, "", group->recheck_last, now,
                                    nowDt.time().hour(), nowDt.time().minute(),
                                    lastDt.date().year(), lastDt.date().month(), lastDt.date().day(),
                                    nowDt.date().year(), nowDt.date().month(), nowDt.date().day())) {
            continue;
        }

        if (busy) {
            scheduled_queue_.MarkRecheckPending(gid);
            continue;
        }

        // Stamped when actually launched so a busy window does not drop the run.
        group->recheck_last = now;
        Configs::dataManager->groupsRepo->Save(group);
        MW_show_log(tr("[pipeline] Scheduled re-check of \"%1\".").arg(group->name));
        run_pipeline_for(group);
        return;
    }
}

void MainWindow::resume_interrupted_tests() {
    if (Configs::dataManager->testCheckpointsRepo == nullptr) return;
    if (pipeline_is_running() || pool_is_running() || testRunner->isRunning()) return;

    const auto checkpoints = Configs::dataManager->testCheckpointsRepo->ListAll();
    for (const auto& cp : checkpoints) {
        auto group = Configs::dataManager->groupsRepo->GetGroup(cp.groupId);
        if (group == nullptr || group->Profiles().isEmpty()) {
            Configs::dataManager->testCheckpointsRepo->Clear(cp.groupId);
            continue;
        }
        if (cp.mode == "pipeline") {
            MW_show_log(tr("[pipeline] Resuming interrupted test plan on \"%1\".").arg(group->name));
            run_pipeline_for(group);
            return;
        }
        if (cp.mode == "url") {
            MW_show_log(tr("[test] Resuming interrupted URL test on \"%1\".").arg(group->name));
            testRunner->runUrlTests(group->Profiles(), {}, {}, group->id, true);
            return;
        }
        if (cp.mode == "speed") {
            TestRunner::SpeedTestOptions opts;
            opts.checkpointGroupId = group->id;
            opts.resumeCheckpoint = true;
            MW_show_log(tr("[test] Resuming interrupted speed test on \"%1\".").arg(group->name));
            testRunner->runSpeedTests(group->Profiles(), opts, {}, {});
            return;
        }
        Configs::dataManager->testCheckpointsRepo->Clear(cp.groupId);
    }
}

void MainWindow::service_watchdog_tick() {
    // One in flight at a time, and its own clock inside a faster timer: the
    // interval is a setting the user can change, and re-creating the timer on
    // every change would be more machinery than reading the number here.
    static std::atomic<bool> checking{false};
    static qint64 lastCheck = 0;

    if (Configs::dataManager->settingsRepo->watchdog_check_id < 0) return;
    // The core is busy measuring something else. A watchdog request queued
    // behind a sweep of a hundred thousand profiles proves nothing about the
    // server carrying traffic right now.
    if (testRunner->isRunning() || pipeline_is_running() || pool_is_running()) return;

    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const int interval = qMax(15, Configs::dataManager->settingsRepo->watchdog_interval_sec);
    if (lastCheck != 0 && now - lastCheck < interval) return;

    bool expected = false;
    if (!checking.compare_exchange_strong(expected, true)) return;
    lastCheck = now;

    runOnNewThread([] {
        Configs::ServiceWatchdog::Tick([](const QString& line) { MW_show_log("[watchdog] " + line); });
        checking = false;
    });
}

void MainWindow::on_menu_set_reference_triggered() {
    const auto selected = get_now_selected_list();
    if (selected.size() != 1) {
        MessageBoxWarning(software_name, tr("Select exactly one profile to use as the reference."));
        return;
    }

    auto group = Configs::dataManager->groupsRepo->CurrentGroup();
    if (group == nullptr) return;

    const int profileID = selected.first();
    const auto profile = Configs::dataManager->profilesRepo->GetProfile(profileID);
    if (profile == nullptr) return;
    // A chain or an auto selector is not a fixed server: the first has hops of
    // its own and the second moves, so neither can serve as the yardstick every
    // other measurement is taken against.
    if (profile->type == "chain" || profile->type == "autoselector") {
        MessageBoxWarning(software_name, tr("A chain or an auto selector cannot be a reference server."));
        return;
    }

    group->reference_profile_id = profileID;
    Configs::dataManager->groupsRepo->Save(group);
    MW_show_log(tr("[pipeline] Reference server for \"%1\" is now \"%2\".")
                    .arg(group->name, profile->outbound->DisplayTypeAndName()));
    refresh_proxy_list();
}

void MainWindow::on_menu_manage_identities_triggered() {
    DialogSubIdentities dialog(this);
    dialog.exec();
}

void MainWindow::on_menu_manage_checks_triggered() {
    DialogServiceChecks dialog(this);
    dialog.exec();
}

void MainWindow::on_menu_manage_plans_triggered() {
    DialogTestPlans dialog(this);
    dialog.exec();
}
