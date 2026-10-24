// v2: per-subscription auto-update schedule.
//
// The global schedule is a PeriodicRunner task with one interval for every
// subscription (`sub_auto_update`). This is the per-group one: a subscription can
// name its own interval, or a time of day, and is then left out of the global
// sweep entirely. Same shape as check_group_rechecks in mainwindow_pipeline.cpp,
// and deliberately on the same minute timer.

#include "include/ui/mainwindow.h"

#include "include/configs/sub/GroupUpdater.hpp"
#include "include/database/GroupsRepo.h"
#include "include/database/entities/Group.h"
#include "include/global/Configs.hpp"
#include "include/ui/mainWindow/MainWindowInternal.h"
#include "include/ui/mainWindow/TestRunner.h"

#include <QDateTime>

namespace {
    // Whether this group's own schedule has come due.
    //
    // "Due" is answered from the stamp rather than from a timer, so a window
    // missed while the program was closed is caught up on the first tick after
    // the next launch instead of silently restarting the clock - the same rule
    // the re-check tick and the periodic runner follow.
    bool scheduleIsDue(const std::shared_ptr<Configs::Group>& group, const QDateTime& now) {
        if (!group->auto_update_at.isEmpty()) {
            const auto at = QTime::fromString(group->auto_update_at, QStringLiteral("HH:mm"));
            // An unparseable time is not "every minute": a stored value nobody
            // can read is a reason to do nothing until it is fixed.
            if (!at.isValid()) return false;
            if (now.time() < at) return false;
            // Once a day. The stamp's local date is what settles it, so a run at
            // 23:59 does not immediately qualify again after midnight.
            if (group->auto_update_last == 0) return true;
            return QDateTime::fromSecsSinceEpoch(group->auto_update_last).date() < now.date();
        }

        if (group->auto_update_minutes <= 0) return false;
        if (group->auto_update_last == 0) return true;
        return now.toSecsSinceEpoch() - group->auto_update_last >=
               static_cast<qint64>(group->auto_update_minutes) * 60;
    }

    QString scheduleDescription(const std::shared_ptr<Configs::Group>& group) {
        if (!group->auto_update_at.isEmpty()) {
            return MainWindow::tr("daily at %1").arg(group->auto_update_at);
        }
        return MainWindow::tr("every %1 min").arg(group->auto_update_minutes);
    }
} // namespace

void MainWindow::check_group_auto_updates() {
    // A refresh rewrites which servers a group holds. Anything already walking
    // that list - a test sweep, a pipeline run, a pool refresh - would have the
    // ground moved under it, and the global sweep or a manual update of the same
    // group would interleave two rewrites. Waiting a minute costs nothing.
    if (UI_update_all_groups_Updating || mw_sub_updating) return;
    if (pipeline_is_running() || pool_is_running() || testRunner->isRunning()) return;

    const auto now = QDateTime::currentDateTime();
    for (const int gid : Configs::dataManager->groupsRepo->GetAllGroupIds()) {
        auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
        if (group == nullptr || group->url.isEmpty() || group->archive) continue;
        if (!group->HasOwnUpdateSchedule()) continue;
        if (!scheduleIsDue(group, now)) continue;

        // Stamped before the run, not after: an update that fails - a panel that
        // is down, a request that times out - would otherwise be retried on every
        // tick for as long as it kept failing.
        group->auto_update_last = now.toSecsSinceEpoch();
        Configs::dataManager->groupsRepo->Save(group);
        MW_show_log(tr("[sub] Scheduled update of \"%1\" (%2)")
                        .arg(group->name, scheduleDescription(group)));

        mw_sub_updating = true;
        Subscription::groupUpdater->AsyncUpdate(group->url, group->id, [] { mw_sub_updating = false; }, false);
        // One group per tick: the flag above is what the next tick will see, and
        // starting a second refresh beside it is exactly what this guards against.
        return;
    }
}
