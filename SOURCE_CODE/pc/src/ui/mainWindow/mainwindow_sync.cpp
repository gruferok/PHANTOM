// LAN sync: the desktop half of the wiring — who builds the bundle, what happens
// to one that arrives, and the menu entry that opens the dialog.
//
// The transport lives in src/sync/LanSyncService.cpp, the payload in
// Configs::Export / Configs::Import. This file is only the seam between them and
// the window: it runs on the UI thread, where the repositories live.

#include "include/ui/mainwindow.h"

#include "include/api/RPC.h"
#include "include/configs/export/MobileBundle.h"
#include "include/configs/import/BundleImporter.h"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupRoles.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/ServiceChecksRepo.h"
#include "include/database/SubIdentitiesRepo.h"
#include "include/database/entities/Group.h"
#include "include/global/Configs.hpp"
#include "include/sync/LanSyncService.h"
#include "include/ui/phantom/DialogLanSync.h"

#include <QJsonArray>

QJsonObject MainWindow::build_sync_bundle() {
    // Everything a peer may want, chosen the same way "Export to phone" chooses:
    // real subscriptions only (the pool, the archive and the groups a plan files
    // into are this machine's bookkeeping), every route profile, every check.
    const auto relations = Configs::ResolveGroupRelations();
    QList<std::shared_ptr<Configs::Group>> groups;
    for (const int id : Configs::dataManager->groupsRepo->GetGroupsTabOrder()) {
        const auto group = Configs::dataManager->groupsRepo->GetGroup(id);
        if (group == nullptr || group->archive || group->url.trimmed().isEmpty()) continue;
        if (id == Configs::dataManager->settingsRepo->pool_group_id) continue;
        if (relations.value(id).role != Configs::GroupRole::Ordinary) continue;
        groups << group;
    }

    const auto routes = Configs::dataManager->routesRepo->GetAllRouteProfiles();
    QList<Configs::ServiceCheck> checks;
    for (const int id : Configs::dataManager->serviceChecksRepo->GetAllCheckIds()) {
        if (const auto check = Configs::dataManager->serviceChecksRepo->GetCheck(id)) checks << *check;
    }

    const auto identityById = [](int id) { return Configs::dataManager->subIdentitiesRepo->GetIdentity(id); };
    const auto serverById = [](int id) -> std::optional<Configs::Export::RuleServer> {
        const auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
        if (profile == nullptr || profile->outbound == nullptr) return std::nullopt;
        return Configs::Export::RuleServer{profile->type, profile->outbound->DisplayName(),
                                           profile->outbound->ExportToLink()};
    };

    const bool sendDeviceHeaders = Configs::dataManager->settingsRepo->sub_send_hwid;
    auto result = Configs::Export::BuildMobileBundle(
        groups, identityById, NetworkRequestHelper::IdentityDefaults(sendDeviceHeaders),
        sendDeviceHeaders, routes, serverById, checks,
        Configs::dataManager->settingsRepo->current_route_id,
        Configs::dataManager->settingsRepo->pool_group_id);

    // Counts only, never the bundle: it carries subscription URLs and cookies.
    MW_show_log(QStringLiteral("[sync] Prepared a bundle: %1 subscriptions, %2 route profiles, "
                               "%3 checks, %4 skipped")
                    .arg(result.bundle.value("subscriptions").toArray().size())
                    .arg(result.bundle.value("routeProfiles").toArray().size())
                    .arg(result.bundle.value("serviceChecks").toArray().size())
                    .arg(result.skipped.size()));
    return result.bundle;
}

QString MainWindow::import_sync_bundle(const QJsonObject &bundle) {
    const auto report = Configs::Import::ImportBundle(bundle);
    if (!report.ok) {
        MW_show_log(QStringLiteral("[sync] Import refused: ") + report.error);
        return report.error;
    }

    MW_show_log(QStringLiteral("[sync] Imported: ") + report.Summary());
    for (const auto &warning : report.warnings) MW_show_log(QStringLiteral("[sync] ") + warning);

    // The tables are rebuilt from the database, so a profile that arrived is
    // visible the moment the dialog closes rather than after a restart.
    refresh_groups();
    if (const auto current = Configs::dataManager->groupsRepo->CurrentGroup()) show_group(current->id);
    refresh_proxy_list();
    return {};
}

void MainWindow::on_menu_lan_sync_triggered() {
    if (lanSync == nullptr) {
        lanSync = std::make_unique<Sync::LanSyncService>();
        // A configured name wins; otherwise the service keeps the hostname.
        if (!Configs::dataManager->settingsRepo->lan_sync_name.trimmed().isEmpty())
            lanSync->setDeviceName(Configs::dataManager->settingsRepo->lan_sync_name);
        lanSync->setBundleProvider([this] { return build_sync_bundle(); });
        lanSync->setBundleReceiver([this](const QJsonObject &bundle) { return import_sync_bundle(bundle); });
        connect(lanSync.get(), &Sync::LanSyncService::info, this,
                [](const QString &line) { MW_show_log(QStringLiteral("[sync] ") + line); });
        connect(lanSync.get(), &Sync::LanSyncService::transferFinished, this,
                [this](const QString &, bool ok, const QString &summary) {
                    // The dialog shows the same thing; this is for the log of a
                    // sync the other device started while the dialog was closed.
                    if (!ok) MW_show_log(QStringLiteral("[sync] ") + summary);
                });
        connect(lanSync.get(), &Sync::LanSyncService::deviceNameChanged, this, [](const QString &name) {
            Configs::dataManager->settingsRepo->lan_sync_name = name;
            Configs::dataManager->settingsRepo->Save();
        });
    }

    if (!lanSync->isRunning()) {
        QString error;
        if (!lanSync->start(&error)) {
            MessageBoxWarning(windowTitle(), error);
            return;
        }
        // The code itself is never written anywhere: the user reads it off the
        // dialog, and the other device is told nothing it did not already have.
        MW_show_log(QStringLiteral("[sync] Listening on port %1").arg(lanSync->tcpPort()));
    }

    DialogLanSync dialog(lanSync.get(), this);
    dialog.exec();
}
