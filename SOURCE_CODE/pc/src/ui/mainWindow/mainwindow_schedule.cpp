// v2: per-subscription auto-update schedule, pool schedule, and queued drain.

#include "include/ui/mainwindow.h"

#include "include/configs/sub/GroupUpdater.hpp"
#include "include/database/GroupsRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/entities/Group.h"
#include "include/global/Configs.hpp"
#include "include/testing/SchedulePolicy.h"
#include "include/ui/mainWindow/MainWindowInternal.h"
#include "include/ui/mainWindow/TestRunner.h"

#include <QDateTime>

namespace {
    bool isGroupScheduleDue(const std::shared_ptr<Configs::Group>& group, const QDateTime& now) {
        const auto lastDt = QDateTime::fromSecsSinceEpoch(group->auto_update_last);
        return Configs::IsScheduleDue(
            group->auto_update_minutes,
            group->auto_update_at.toStdString(),
            group->auto_update_last,
            now.toSecsSinceEpoch(),
            now.time().hour(),
            now.time().minute(),
            lastDt.date().year(),
            lastDt.date().month(),
            lastDt.date().day(),
            now.date().year(),
            now.date().month(),
            now.date().day());
    }

    QString scheduleDescription(const std::shared_ptr<Configs::Group>& group) {
        if (!group->auto_update_at.isEmpty()) {
            return MainWindow::tr("daily at %1").arg(group->auto_update_at);
        }
        return MainWindow::tr("every %1 min").arg(group->auto_update_minutes);
    }

    QString poolScheduleDescription() {
        const auto& settings = Configs::dataManager->settingsRepo;
        if (!settings->pool_auto_update_at.isEmpty()) {
            return MainWindow::tr("daily at %1").arg(settings->pool_auto_update_at);
        }
        return MainWindow::tr("every %1 min").arg(settings->pool_auto_update_minutes);
    }
} // namespace

void MainWindow::check_group_auto_updates() {
    const auto now = QDateTime::currentDateTime();
    const bool busy = UI_update_all_groups_Updating || mw_sub_updating ||
                          pipeline_is_running() || pool_is_running() || (testRunner != nullptr && testRunner->isRunning()) ||
                          Configs::dataManager->settingsRepo->prepare_exit;

    bool launched = false;
    for (const int gid : Configs::dataManager->groupsRepo->GetAllGroupIds()) {
        auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
        if (group == nullptr || group->url.isEmpty() || group->archive) continue;
        if (!group->HasOwnUpdateSchedule()) continue;
        if (!isGroupScheduleDue(group, now)) continue;

        if (busy || launched) {
            scheduled_queue_.MarkSubscriptionPending(gid);
            continue;
        }

        // Stamped when launched so busy ticks queue without losing or re-firing.
        group->auto_update_last = now.toSecsSinceEpoch();
        Configs::dataManager->groupsRepo->Save(group);
        MW_show_log(tr("[sub] Scheduled update of \"%1\" (%2)")
                        .arg(group->name, scheduleDescription(group)));

        mw_sub_updating = true;
        launched = true;
        Subscription::groupUpdater->AsyncUpdate(
            group->url, group->id,
            [this] {
                mw_sub_updating = false;
                drain_scheduled_queue();
            },
            false);
    }
}

void MainWindow::check_pool_auto_updates() {
    const auto& settings = Configs::dataManager->settingsRepo;
    if (settings->prepare_exit) return;
    if (settings->pool_auto_update_minutes <= 0 && settings->pool_auto_update_at.isEmpty()) return;

    const auto now = QDateTime::currentDateTime();
    const auto lastDt = QDateTime::fromSecsSinceEpoch(settings->pool_auto_update_last);
    if (!Configs::IsScheduleDue(
            settings->pool_auto_update_minutes,
            settings->pool_auto_update_at.toStdString(),
            settings->pool_auto_update_last,
            now.toSecsSinceEpoch(),
            now.time().hour(),
            now.time().minute(),
            lastDt.date().year(),
            lastDt.date().month(),
            lastDt.date().day(),
            now.date().year(),
            now.date().month(),
            now.date().day())) {
        return;
    }

    if (UI_update_all_groups_Updating || mw_sub_updating ||
        pipeline_is_running() || pool_is_running() || testRunner->isRunning()) {
        scheduled_queue_.MarkPoolPending();
        return;
    }

    settings->pool_auto_update_last = now.toSecsSinceEpoch();
    settings->Save();
    MW_show_log(tr("[pool] Scheduled pool refresh (%1).").arg(poolScheduleDescription()));
    refresh_pool();
}

void MainWindow::drain_scheduled_queue() {
    const auto& settings = Configs::dataManager->settingsRepo;
    if (settings->prepare_exit) return;
    if (UI_update_all_groups_Updating || mw_sub_updating ||
        pipeline_is_running() || pool_is_running() ||
        (testRunner != nullptr && testRunner->isRunning())) {
        return;
    }

    while (scheduled_queue_.HasPending()) {
        const auto task = scheduled_queue_.TakeNext();
        const qint64 nowEpoch = QDateTime::currentSecsSinceEpoch();

        if (task.kind == Configs::ScheduledTaskKind::PoolUpdate) {
            if (settings->pool_auto_update_minutes <= 0 && settings->pool_auto_update_at.isEmpty()) continue;
            settings->pool_auto_update_last = nowEpoch;
            settings->Save();
            MW_show_log(tr("[pool] Running queued pool refresh (%1).").arg(poolScheduleDescription()));
            refresh_pool();
            return;
        }

        if (task.kind == Configs::ScheduledTaskKind::GroupRecheck) {
            auto group = Configs::dataManager->groupsRepo->GetGroup(task.groupId);
            if (group == nullptr || group->recheck_minutes <= 0) continue;
            group->recheck_last = nowEpoch;
            Configs::dataManager->groupsRepo->Save(group);
            MW_show_log(tr("[pipeline] Running queued re-check of \"%1\".").arg(group->name));
            run_pipeline_for(group);
            return;
        }

        if (task.kind == Configs::ScheduledTaskKind::SubscriptionUpdate) {
            auto group = Configs::dataManager->groupsRepo->GetGroup(task.groupId);
            if (group == nullptr || group->url.isEmpty() || group->archive || !group->HasOwnUpdateSchedule()) {
                continue;
            }
            group->auto_update_last = nowEpoch;
            Configs::dataManager->groupsRepo->Save(group);
            MW_show_log(tr("[sub] Running queued update of \"%1\" (%2)")
                            .arg(group->name, scheduleDescription(group)));
            mw_sub_updating = true;
            Subscription::groupUpdater->AsyncUpdate(
                group->url, group->id,
                [this] {
                    mw_sub_updating = false;
                    drain_scheduled_queue();
                },
                false);
            return;
        }
    }
}
