#include "include/ui/phantom/DialogExportMobile.h"

#include "include/database/GroupRoles.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/ServiceChecksRepo.h"
#include "include/database/SubIdentitiesRepo.h"
#include "include/global/Configs.hpp"
#include "include/global/HTTPRequestHelper.hpp"
#include "include/global/Utils.hpp"

#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QGridLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

using namespace Configs;

namespace {
    QListWidget* checkList(QWidget* parent) {
        auto* list = new QListWidget(parent);
        // Names are laid out elided on one line and never measured: a name can
        // run to thousands of characters.
        list->setUniformItemSizes(true);
        list->setWordWrap(false);
        list->setTextElideMode(Qt::ElideRight);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        return list;
    }

    void addChecked(QListWidget* list, int id, const QString& name) {
        auto* item = new QListWidgetItem(name, list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
        item->setData(Qt::UserRole, id);
    }

    QList<int> checkedIds(const QListWidget* list) {
        QList<int> ids;
        for (int i = 0; i < list->count(); ++i) {
            const auto* item = list->item(i);
            if (item->checkState() == Qt::Checked) ids << item->data(Qt::UserRole).toInt();
        }
        return ids;
    }
} // namespace

DialogExportMobile::DialogExportMobile(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Export to phone"));
    resize(820, 560);
    buildUi();
    fillLists();
}

void DialogExportMobile::buildUi() {
    auto* layout = new QVBoxLayout(this);

    auto* intro = new QLabel(tr("Choose what PHANTOM Mobile should get. Import the link or the file on the phone: "
                                "matching subscriptions (by URL), profiles and checks (by name) are replaced."),
                             this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* grid = new QGridLayout();
    groups_ = checkList(this);
    routes_ = checkList(this);
    checks_ = checkList(this);
    grid->addWidget(new QLabel(tr("Subscriptions"), this), 0, 0);
    grid->addWidget(new QLabel(tr("Route profiles"), this), 0, 1);
    grid->addWidget(new QLabel(tr("Service checks"), this), 0, 2);
    grid->addWidget(groups_, 1, 0);
    grid->addWidget(routes_, 1, 1);
    grid->addWidget(checks_, 1, 2);
    layout->addLayout(grid, 1);

    auto* warning = new QLabel(tr("The bundle carries subscription tokens and Google session cookies: "
                                  "send it only to your own phone."),
                               this);
    warning->setWordWrap(true);
    warning->setStyleSheet(QStringLiteral("font-weight: bold;"));
    layout->addWidget(warning);

    report_ = new QPlainTextEdit(this);
    report_->setReadOnly(true);
    report_->setMaximumHeight(140);
    report_->setPlaceholderText(tr("What was exported and what was left out appears here."));
    layout->addWidget(report_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* copyButton = buttons->addButton(tr("Copy link"), QDialogButtonBox::ActionRole);
    auto* saveButton = buttons->addButton(tr("Save file..."), QDialogButtonBox::ActionRole);
    connect(copyButton, &QPushButton::clicked, this, &DialogExportMobile::copyLink);
    connect(saveButton, &QPushButton::clicked, this, &DialogExportMobile::saveFile);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

void DialogExportMobile::fillLists() {
    // Only real subscriptions: the pool, the groups a plan files into and the
    // archive are this machine's bookkeeping, not something a phone updates.
    const auto relations = ResolveGroupRelations();
    for (const int id : dataManager->groupsRepo->GetGroupsTabOrder()) {
        const auto group = dataManager->groupsRepo->GetGroup(id);
        if (group == nullptr || group->archive || group->url.trimmed().isEmpty()) continue;
        if (id == dataManager->settingsRepo->pool_group_id) continue;
        if (relations.value(id).role != GroupRole::Ordinary) continue;
        addChecked(groups_, id, group->name);
    }

    for (const auto& route : dataManager->routesRepo->GetAllRouteProfiles()) {
        if (route == nullptr) continue;
        QString name = route->name;
        if (route->id == dataManager->settingsRepo->current_route_id) name += tr(" (active)");
        addChecked(routes_, route->id, name);
    }

    for (const int id : dataManager->serviceChecksRepo->GetAllCheckIds()) {
        if (const auto check = dataManager->serviceChecksRepo->GetCheck(id)) addChecked(checks_, id, check->name);
    }
}

Export::MobileBundleOptions DialogExportMobile::selection() const {
    Export::MobileBundleOptions options;
    options.groupIds = checkedIds(groups_);
    options.routeProfileIds = checkedIds(routes_);
    options.checkIds = checkedIds(checks_);
    options.activeRouteId = dataManager->settingsRepo->current_route_id;
    return options;
}

std::optional<Export::MobileBundleResult> DialogExportMobile::exportSelection() {
    const auto options = selection();
    if (options.groupIds.isEmpty() && options.routeProfileIds.isEmpty() && options.checkIds.isEmpty()) {
        MessageBoxWarning(windowTitle(), tr("Nothing is selected."));
        return std::nullopt;
    }

    QList<std::shared_ptr<Group>> groups;
    for (const int id : options.groupIds) {
        if (auto group = dataManager->groupsRepo->GetGroup(id)) groups << group;
    }
    QList<std::shared_ptr<RouteProfile>> routes;
    for (const int id : options.routeProfileIds) {
        if (auto route = dataManager->routesRepo->GetRouteProfile(id)) routes << route;
    }
    QList<ServiceCheck> checks;
    for (const int id : options.checkIds) {
        if (const auto check = dataManager->serviceChecksRepo->GetCheck(id)) checks << *check;
    }

    const auto identityById = [](int id) { return dataManager->subIdentitiesRepo->GetIdentity(id); };
    const auto serverById = [](int id) -> std::optional<Export::RuleServer> {
        const auto profile = dataManager->profilesRepo->GetProfile(id);
        if (profile == nullptr || profile->outbound == nullptr) return std::nullopt;
        return Export::RuleServer{profile->type, profile->outbound->DisplayName(), profile->outbound->ExportToLink()};
    };

    // The same persona every subscription request of this PC carries, so the
    // phone does not register with the panel as a new device.
    const bool sendDeviceHeaders = dataManager->settingsRepo->sub_send_hwid;
    auto result = Export::BuildMobileBundle(groups, identityById, NetworkRequestHelper::IdentityDefaults(sendDeviceHeaders),
                                            sendDeviceHeaders, routes, serverById, checks, options.activeRouteId,
                                            dataManager->settingsRepo->pool_group_id);

    const int subs = result.bundle["subscriptions"].toArray().size();
    const int profiles = result.bundle["routeProfiles"].toArray().size();
    const int probes = result.bundle["serviceChecks"].toArray().size();
    // Counts only: the bundle itself carries tokens and cookies.
    MW_show_log(QStringLiteral("[export] Mobile bundle: %1 subscriptions, %2 routes, %3 checks, %4 skipped")
                    .arg(subs).arg(profiles).arg(probes).arg(result.skipped.size()));

    QStringList report{tr("Exported: %1 subscriptions, %2 route profiles, %3 service checks.").arg(subs).arg(profiles).arg(probes)};
    if (result.skipped.isEmpty()) {
        report << tr("Nothing was left out.");
    } else {
        report << tr("Left out (%1):").arg(result.skipped.size());
        report << result.skipped;
    }
    report_->setPlainText(report.join('\n'));
    return result;
}

void DialogExportMobile::copyLink() {
    const auto result = exportSelection();
    if (!result.has_value()) return;
    const QString link = Export::EncodeDeepLink(result->bundle);
    if (link.size() > Export::kMaxDeepLinkLength) {
        MessageBoxWarning(windowTitle(), tr("The link is too long (%1 KB): save a file instead.").arg(link.size() / 1024));
        return;
    }
    QApplication::clipboard()->setText(link);
    report_->appendPlainText(tr("Link copied to the clipboard (%1 KB).").arg((link.size() + 1023) / 1024));
}

void DialogExportMobile::saveFile() {
    const auto result = exportSelection();
    if (!result.has_value()) return;
    QString path = QFileDialog::getSaveFileName(this, tr("Save bundle"), QStringLiteral("phantom-bundle.phantom"),
                                                tr("PHANTOM bundle (*.phantom)"));
    if (path.isEmpty()) return;
    if (!path.endsWith(QStringLiteral(".phantom"), Qt::CaseInsensitive)) path += QStringLiteral(".phantom");

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        MessageBoxWarning(windowTitle(), tr("Cannot write %1: %2").arg(path, file.errorString()));
        return;
    }
    const QByteArray json = QJsonDocument(result->bundle).toJson(QJsonDocument::Indented);
    if (file.write(json) != json.size() || !file.flush()) {
        MessageBoxWarning(windowTitle(), tr("Cannot write %1: %2").arg(path, file.errorString()));
        return;
    }
    file.close();
    report_->appendPlainText(tr("Saved to %1.").arg(path));
}
