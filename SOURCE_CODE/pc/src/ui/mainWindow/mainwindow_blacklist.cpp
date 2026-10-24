// v2: subscription blacklist - the main-window half of it.
//
// Kept in a file of PHANTOM's own rather than folded into mainwindow_profiles.cpp,
// for the same reason mainwindow_pipeline.cpp exists: the profile file is upstream
// code we still merge from, and every line added there is paid for again.

#include "include/ui/mainwindow.h"

#include "include/database/BlacklistRepo.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/entities/Group.h"
#include "include/global/Configs.hpp"
#include "include/ui/phantom/DialogGroupBlacklist.h"

#include <QMessageBox>

int MainWindow::blacklist_profiles(const std::shared_ptr<Configs::Group> &group, const QList<int> &profileIDs,
                                   const QString &reason, const QString &source) {
    if (group == nullptr || profileIDs.isEmpty()) return 0;
    // Only a subscription has a list: the ban means "do not accept this server
    // from the remote again", and a local group has no remote to refuse.
    if (group->url.isEmpty()) return 0;

    const auto profiles = Configs::dataManager->profilesRepo->GetProfileBatch(profileIDs);
    const int added = Configs::dataManager->blacklistRepo->AddBatch(group->id, profiles, reason, source);
    if (added > 0) {
        MW_show_log(tr("[sub] Blacklisted %1 server(s) in \"%2\".").arg(added).arg(group->name));
    }
    return added;
}

void MainWindow::show_group_blacklist(const std::shared_ptr<Configs::Group> &group) {
    if (group == nullptr || group->url.isEmpty()) return;
    auto* dialog = new DialogGroupBlacklist(group, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
}

void MainWindow::on_menu_delete_blacklist_triggered() {
    const auto entIDs = get_now_selected_list();
    if (entIDs.isEmpty()) return;

    auto group = Configs::dataManager->groupsRepo->CurrentGroup();
    if (group == nullptr) return;
    if (group->url.isEmpty()) {
        MessageBoxWarning(software_name,
                          tr("This group is not a subscription, so there is nothing to blacklist it in."));
        return;
    }

    // The same confirmation gate as a plain delete, including the setting that
    // turns it off: this does strictly more than a delete, and asking twice as
    // often as the user asked to be asked would train them to click through it.
    if (!Configs::dataManager->settingsRepo->skip_delete_confirmation &&
        QMessageBox::question(this, tr("Confirmation"),
                              tr("Remove %1 item(s) and blacklist them in \"%2\"?")
                                  .arg(entIDs.count())
                                  .arg(group->name)) != QMessageBox::StandardButton::Yes) {
        return;
    }

    // Banned before deleting: the ban is built from the profile's identity, and
    // after BatchDeleteProfiles there is no profile left to read it from.
    blacklist_profiles(group, entIDs, tr("manual"), QStringLiteral("manual"));

    QList<int> doomed = entIDs;
    Configs::dataManager->profilesRepo->BatchDeleteProfiles(doomed, true);
    refresh_proxy_list({}, true, RefreshAnchor::Removal);
}
