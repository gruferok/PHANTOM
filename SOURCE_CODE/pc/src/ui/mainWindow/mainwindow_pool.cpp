#include "include/ui/mainwindow.h"

#include "include/configs/pool/PoolUpdater.h"
#include "include/database/GroupsRepo.h"
#include "include/global/Configs.hpp"
#include "include/ui/phantom/DialogPoolSources.h"

#include <atomic>

namespace {
    // A refresh moves servers between the pool and the quarantine, and two of
    // them interleaving would reconcile the same pool twice against two
    // different snapshots.
    std::atomic<bool> poolRefreshing = false;

    // Set from the UI thread, polled by the updater between sources and between
    // the addresses of one source. Cleared when a refresh starts.
    std::atomic<bool> poolStop = false;
    std::atomic<bool> poolPaused = false;
} // namespace

bool MainWindow::pool_is_running() { return poolRefreshing.load(); }
bool MainWindow::pool_is_paused() { return poolPaused.load(); }

bool MainWindow::pool_request_stop() {
    if (!poolRefreshing.load()) return false;
    poolStop.store(true);
    poolPaused.store(false);
    return true;
}

bool MainWindow::pool_request_pause() {
    if (!poolRefreshing.load()) return false;
    poolPaused.store(true);
    return true;
}

bool MainWindow::pool_request_resume() {
    if (!poolRefreshing.load()) return false;
    poolPaused.store(false);
    return true;
}

void MainWindow::on_menu_manage_sources_triggered() {
    DialogPoolSources dialog(this);
    dialog.exec();
    // The dialog deliberately does not start the refresh itself: it needs a
    // thread, the log and possibly a full test run afterwards, all of which
    // live here.
    if (dialog.RefreshRequested()) refresh_pool();
}

void MainWindow::refresh_pool() {
    bool expected = false;
    if (!poolRefreshing.compare_exchange_strong(expected, true)) {
        MessageBoxWarning(software_name, tr("A pool refresh is already in progress."));
        return;
    }

    poolStop = false;
    poolPaused = false;
    MW_show_log(tr("[pool] Refreshing sources..."));

    runOnNewThread([this] {
        // The "already refreshing" flag must come down whatever happens below:
        // the workers are fire-and-forget, and the first refresh whose update
        // path blows up halfway would otherwise leave the flag standing and
        // lock every later refresh out for good. A destructor is the one way
        // to guarantee that on every path out of this lambda. Timing on the
        // happy path is unchanged in effect: the results lambda below is
        // already queued on the UI thread when this runs, so it is applied
        // before any later click can start a new refresh.
        struct FlagDown {
            std::atomic<bool> &flag;
            ~FlagDown() { flag = false; }
        } flagDown{poolRefreshing};
        auto report = Configs::PoolUpdater::Run(
            [](const QString& line) { MW_show_log("[pool] " + line); },
            [] { return poolStop.load(); },
            [] { return poolPaused.load(); });

        poolRefreshing.store(false);

        runOnUiThread([this, report] {
            refresh_proxy_list();

            if (report.aborted) {
                MessageBoxWarning(software_name, tr("Pool refresh cancelled: %1").arg(report.abortReason));
                drain_scheduled_queue();
                return;
            }

            QStringList failed;
            for (const auto& source : report.sources) {
                if (source.ok) continue;
                // A list source that lost one address of forty is a different
                // event from one that answered nothing, and the log has to be
                // able to tell them apart.
                failed << (source.urlsTotal > 1
                               ? tr("%1 (%2 of %3 addresses)")
                                     .arg(source.name)
                                     .arg(source.urlsOk)
                                     .arg(source.urlsTotal)
                               : source.name);
            }
            if (!failed.isEmpty()) {
                // Not fatal - whatever did answer was still applied, and a
                // source that missed an address keeps the servers it could not
                // re-check this time - but silence here would look like those
                // servers simply vanished.
                MW_show_log(tr("[pool] %1 of %2 sources did not refresh completely: %3")
                                .arg(failed.size())
                                .arg(report.sources.size())
                                .arg(failed.join(", ")));
            }

            if (!Configs::dataManager->settingsRepo->pool_run_plan_after_update) {
                drain_scheduled_queue();
                return;
            }

            auto pool = Configs::dataManager->groupsRepo->GetGroup(report.poolGroupID);
            if (pool == nullptr) {
                drain_scheduled_queue();
                return;
            }
            run_pipeline_for(pool);
        });
    });
}
