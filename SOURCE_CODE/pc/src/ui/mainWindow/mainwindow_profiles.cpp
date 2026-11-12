#include "include/ui/mainwindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QFile>
#include <QGuiApplication>
#include <QItemSelectionModel>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QModelIndex>
#include <QMutex>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QThread>
#include <QThreadPool>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <atomic>
#include <ranges>

#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusInterface>
#endif

#include "3rdparty/QrDecoder.h"
#include "3rdparty/qrcodegen.hpp"

#include "include/configs/generate.h"
#include "include/configs/sub/GroupUpdater.hpp"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/ui/mainWindow/MainWindowInternal.h"
#include "include/ui/profile/dialog_edit_profile.h"
#include "include/ui/utils/ProfilesTableModel.h"

namespace {
    // How many profile names a removal confirmation lists before eliding.
    constexpr int removeListPreviewLimit = 20;

    // Target picker for "Move to group...". Group names repeat - a subscription
    // and the quarantine made for it differ by a suffix - so the ids ride along
    // as item data rather than being parsed back out of the text. Returns -1
    // when there is nothing to offer or the user cancelled.
    int askForTargetGroup(QWidget *parent, int excludeGroupID) {
        QDialog dialog(parent);
        dialog.setWindowTitle(QObject::tr("Move to group"));
        auto *layout = new QVBoxLayout(&dialog);
        layout->addWidget(new QLabel(QObject::tr("Move the selected profiles to:"), &dialog));

        auto *groups = new QComboBox(&dialog);
        for (const int gid: Configs::dataManager->groupsRepo->GetGroupsTabOrder()) {
            if (gid == excludeGroupID) continue;
            const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
            // Archived groups are put out of the way on purpose; offering them
            // here would be a way to mislay a profile by accident.
            if (group == nullptr || group->archive) continue;
            groups->addItem(group->name, gid);
        }
        if (groups->count() == 0) {
            MessageBoxWarning(software_name, QObject::tr("There is no other group to move these profiles to."));
            return -1;
        }
        layout->addWidget(groups);

        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(buttons);

        if (dialog.exec() != QDialog::Accepted) return -1;
        return groups->currentData().toInt();
    }
}

void MainWindow::on_profilesTableView_doubleClicked(const QModelIndex &index) {
    if (!index.isValid() || !profilesTableModel) return;
    int id = index.data(ProfilesTableModel::ProfileIdRole).toInt();
    if (select_mode) {
        finish_select_mode(id);
        return;
    }
    auto dialog = new DialogEditProfile("", id, this);
    connect(dialog, &QDialog::finished, dialog, &QDialog::deleteLater);
}

void MainWindow::on_menu_add_from_input_triggered() {
    auto dialog = new DialogEditProfile("autoselector", Configs::dataManager->settingsRepo->current_group, this);
    connect(dialog, &QDialog::finished, dialog, &QDialog::deleteLater);
}

void MainWindow::on_menu_add_from_clipboard_triggered() {
    auto clipboard = QApplication::clipboard()->text();
    import_or_handle_deeplink(clipboard);
}

void MainWindow::on_menu_clone_triggered() {
    auto entIDs = get_now_selected_list();
    if (entIDs.isEmpty()) return;

    auto btn = QMessageBox::question(this, tr("Clone"), tr("Clone %1 item(s)").arg(entIDs.count()));
    if (btn != QMessageBox::Yes) return;

    QStringList sls;
    auto ents = Configs::dataManager->profilesRepo->GetProfileBatch(entIDs);
    for (const auto &ent: ents) {
        sls << ent->outbound->ExportJsonLink();
    }

    Subscription::groupUpdater->AsyncUpdate(sls.join("\n"));
}

// The action has been in the .ui since upstream, but it was in no menu and had
// no handler - so a profile that landed in the wrong group could only be deleted
// and entered again. Which group a profile is in decides which subscription
// update, test plan and pipeline touches it, so this is not cosmetic.
void MainWindow::on_menu_move_triggered() {
    auto entIDs = get_now_selected_list();
    if (entIDs.isEmpty()) {
        MessageBoxWarning(software_name, tr("Select the profiles to move first."));
        return;
    }
    // A pipeline run and a pool refresh both file profiles into other groups
    // themselves; a move landing between two of their steps would leave the
    // membership lists disagreeing with the run's own bookkeeping.
    if (pipeline_is_running() || pool_is_running()) {
        MessageBoxWarning(software_name, tr("A run that moves profiles is in progress. Wait for it to finish."));
        return;
    }

    const auto currentGroup = Configs::dataManager->groupsRepo->CurrentGroup();
    const int targetID = askForTargetGroup(this, currentGroup == nullptr ? -1 : currentGroup->id);
    if (targetID < 0) return;
    const auto target = Configs::dataManager->groupsRepo->GetGroup(targetID);
    if (target == nullptr) return;

    const int moved = Configs::dataManager->profilesRepo->MoveProfilesToGroup(entIDs, targetID);
    // The rows have left this group, so the table is rebuilt rather than
    // repainted; the removal anchor keeps the view where the user was looking.
    refresh_proxy_list({}, true, RefreshAnchor::Removal);
    MW_show_log(tr("[profile] Moved %1 of %2 selected profile(s) to \"%3\".")
                    .arg(moved).arg(entIDs.size()).arg(target->name));
}

void MainWindow::on_menu_delete_repeat_triggered() {
    QList<std::shared_ptr<Configs::Profile>> out;
    QList<std::shared_ptr<Configs::Profile>> out_del;

    // One batch keeps every profile alive for both calls, which is what makes the
    // by-pointer difference below identify the duplicates.
    const auto groupProfiles = Configs::dataManager->profilesRepo->GetProfileBatch(
        Configs::dataManager->groupsRepo->CurrentGroup()->Profiles());
    Configs::ProfileFilter::Uniq(groupProfiles, out, false);
    Configs::ProfileFilter::OnlyInSrc_ByPointer(groupProfiles, out, out_del);

    int remove_display_count = 0;
    QString remove_display;
    for (const auto &ent: out_del) {
        remove_display += ent->outbound->DisplayTypeAndName() + " \n ";
        if (++remove_display_count == removeListPreviewLimit) {
            remove_display += " ... ";
            break;
        }
    }

    if (!out_del.empty() &&
        (Configs::dataManager->settingsRepo->skip_delete_confirmation || QMessageBox::question(this, tr("Confirmation"), tr("Remove %1 item(s) ?").arg(out_del.length()) + "\n" + remove_display) == QMessageBox::StandardButton::Yes)) {
        QList<int> del_ids;
        for (const auto &ent: out_del) {
            del_ids += ent->id;
        }
        Configs::dataManager->profilesRepo->BatchDeleteProfiles(del_ids, true);
        refresh_proxy_list({}, true, RefreshAnchor::Removal);
    }
}

void MainWindow::on_menu_delete_triggered() {
    auto entIDs = get_now_selected_list();
    if (entIDs.count() == 0) return;
    if (Configs::dataManager->settingsRepo->skip_delete_confirmation || QMessageBox::question(this, tr("Confirmation"), QString(tr("Remove %1 item(s) ?")).arg(entIDs.count()))==QMessageBox::StandardButton::Yes) {
        Configs::dataManager->profilesRepo->BatchDeleteProfiles(entIDs, true);
        refresh_proxy_list({}, true, RefreshAnchor::Removal);
    }
}

void MainWindow::on_menu_reset_traffic_triggered() {
    auto entIDs = get_now_selected_list();
    if (entIDs.count() == 0) return;
    auto ents = Configs::dataManager->profilesRepo->GetProfileBatch(entIDs);
    if (ents.empty()) return;
    for (const auto& ent: ents) {
        ent->ResetTraffic();
        Configs::dataManager->profilesRepo->SaveTraffic(ent);
    }
    if (auto group = Configs::dataManager->groupsRepo->GetGroup(ents.first()->gid); group &&
        group->calculated_column_width.size() > ProfilesTableModel::ColTraffic)
        group->calculated_column_width[ProfilesTableModel::ColTraffic] = 0;
    refresh_proxy_list(entIDs);
}

void MainWindow::on_menu_copy_links_triggered() {
    if (ui->masterLogBrowser->hasFocus()) {
        ui->masterLogBrowser->copy();
        return;
    }
    auto entIDs = get_now_selected_list();
    QStringList links;
    auto ents = Configs::dataManager->profilesRepo->GetProfileBatch(entIDs);
    for (const auto &ent: ents) {
        auto link = ent->outbound->ExportToLink();
        if (link.isEmpty()) link = ent->outbound->ExportJsonLink();
        links += link;
    }
    if (links.length() == 0) return;
    QApplication::clipboard()->setText(links.join("\n"));
    MW_show_log(tr("Copied %1 item(s)").arg(links.length()));
}

void MainWindow::on_menu_copy_links_nkr_triggered() {
    auto entIDs = get_now_selected_list();
    QStringList links;
    auto ents = Configs::dataManager->profilesRepo->GetProfileBatch(entIDs);
    for (const auto &ent: ents) {
        links += ent->outbound->ExportJsonLink();
    }
    if (links.length() == 0) return;
    QApplication::clipboard()->setText(links.join("\n"));
    MW_show_log(tr("Copied %1 item(s)").arg(links.length()));
}

void MainWindow::on_menu_export_config_triggered() {
    auto ents = get_now_selected_list();
    if (ents.count() != 1) return;
    auto ent = Configs::dataManager->profilesRepo->GetProfile(ents.first());

    auto result = Configs::BuildSingBoxConfig(ent);
    // v2: hot swap — a config straight out of the builder routes through
    // `phantom-slot` outbounds, which only PhantomCore understands. Fold each slot
    // back into its target so the exported JSON runs on a plain sing-box.
    QString config_core = QJsonObject2QString(Configs::FoldSlots(result->coreConfig), true);
    QApplication::clipboard()->setText(config_core);

    QMessageBox msg(QMessageBox::Information, tr("Config copied"), config_core);
    QPushButton *button_1 = msg.addButton(tr("Copy core config"), QMessageBox::YesRole);
    QPushButton *button_2 = msg.addButton(tr("Copy test config"), QMessageBox::YesRole);
    msg.addButton(QMessageBox::Ok);
    msg.setEscapeButton(QMessageBox::Ok);
    msg.setDefaultButton(QMessageBox::Ok);
    msg.exec();
    if (msg.clickedButton() == button_1) {
        result = BuildSingBoxConfig(ent);
        if (!result->error.isEmpty()) {
            MessageBoxWarning("Build config error", result->error);
            return;
        }
        config_core = QJsonObject2QString(Configs::FoldSlots(result->coreConfig), true);
        QApplication::clipboard()->setText(config_core);
    } else if (msg.clickedButton() == button_2) {
        auto res = Configs::BuildTestConfig({ent});
        if (!res->error.isEmpty()) {
            MessageBoxWarning("Build Test config error", res->error);
            return;
        }
        // An Xray full config is tested as its own sing-box+Xray pair rather than joining
        // the shared batch, so surface that wrapper to keep "Copy test config" meaningful.
        if (!res->xrayFullConfigs.isEmpty()) config_core = res->xrayFullConfigs.first();
        else config_core = QJsonObject2QString(res->coreConfig, true);
        QApplication::clipboard()->setText(config_core);
    }
}

void MainWindow::display_qr_link(bool nkrFormat) {
    auto ents = get_now_selected_list();
    if (ents.count() != 1) return;

    class W : public QDialog {
    public:
        QLabel *l = nullptr;
        QCheckBox *cb = nullptr;
        //
        QPlainTextEdit *l2 = nullptr;
        QImage im;
        //
        QString link;
        QString link_deep;

        void show_qr(const QSize &size) const {
            auto side = size.height() - 20 - l2->size().height() - cb->size().height();
            l->setPixmap(QPixmap::fromImage(im.scaled(side, side, Qt::KeepAspectRatio, Qt::FastTransformation),
                                            Qt::MonoOnly));
            l->resize(side, side);
        }

        void refresh(bool is_deep) {
            auto link_display = is_deep ? link_deep : link;
            l2->setPlainText(link_display);
            constexpr qint32 qr_padding = 2;
            //
            try {
                qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(link_display.toUtf8().data(), qrcodegen::QrCode::Ecc::MEDIUM);
                qint32 sz = qr.getSize();
                im = QImage(sz + qr_padding * 2, sz + qr_padding * 2, QImage::Format_RGB32);
                QRgb black = qRgb(0, 0, 0);
                QRgb white = qRgb(255, 255, 255);
                im.fill(white);
                for (int y = 0; y < sz; y++)
                    for (int x = 0; x < sz; x++)
                        if (qr.getModule(x, y))
                            im.setPixel(x + qr_padding, y + qr_padding, black);
                show_qr(size());
            } catch (const std::exception &ex) {
                QMessageBox::warning(nullptr, "error", ex.what());
            }
        }

        // `showDeep` picks the encoding to open on; the checkbox still switches.
        W(const QString &link_, const QString &link_deep_, bool showDeep) {
            link = link_;
            link_deep = link_deep_;
            //
            setLayout(new QVBoxLayout);
            setMinimumSize(256, 256);
            QSizePolicy sizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
            sizePolicy.setHeightForWidth(true);
            setSizePolicy(sizePolicy);
            //
            l = new QLabel();
            l->setMinimumSize(256, 256);
            l->setMargin(6);
            l->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            l->setScaledContents(true);
            layout()->addWidget(l);
            cb = new QCheckBox;
            cb->setText("Deep Link");
            // Set before wiring toggled, so refresh() below draws it just once.
            cb->setChecked(showDeep);
            layout()->addWidget(cb);
            l2 = new QPlainTextEdit();
            l2->setReadOnly(true);
            layout()->addWidget(l2);
            //
            connect(cb, &QCheckBox::toggled, this, &W::refresh);
            refresh(showDeep);
        }

        void resizeEvent(QResizeEvent *resizeEvent) override {
            show_qr(resizeEvent->size());
        }
    };

    auto ent = Configs::dataManager->profilesRepo->GetProfile(ents.first());
    auto link = ent->outbound->ExportToLink();
    auto link_deep = ent->outbound->ExportJsonLink();
    // Some protocols have no share-link form; fall back rather than encode "".
    auto w = new W(link, link_deep, nkrFormat || link.isEmpty());
    w->setWindowTitle(ent->outbound->DisplayTypeAndName());
    w->exec();
    w->deleteLater();
}

#ifdef Q_OS_LINUX
OrgFreedesktopPortalRequestInterface::OrgFreedesktopPortalRequestInterface(
  const QString& service,
  const QString& path,
  const QDBusConnection& connection,
  QObject* parent)
  : QDBusAbstractInterface(service,
                           path,
                           "org.freedesktop.portal.Request",
                           connection,
                           parent)
{}

OrgFreedesktopPortalRequestInterface::~OrgFreedesktopPortalRequestInterface() {}
#endif

static QPixmap grabScreen(QScreen* screen, bool& ok)
{
    QPixmap p;
    QRect geom = screen->geometry();
#ifdef Q_OS_LINUX
    if (qEnvironmentVariable("XDG_SESSION_TYPE") == "wayland" || qEnvironmentVariable("WAYLAND_DISPLAY").contains("wayland", Qt::CaseInsensitive)) {
        QDBusInterface screenshotInterface(
          QStringLiteral("org.freedesktop.portal.Desktop"),
          QStringLiteral("/org/freedesktop/portal/desktop"),
          QStringLiteral("org.freedesktop.portal.Screenshot"));

        // unique token
        QString token =
          QUuid::createUuid().toString().remove('-').remove('{').remove('}');

        // premake interface
        auto* request = new OrgFreedesktopPortalRequestInterface(
          QStringLiteral("org.freedesktop.portal.Desktop"),
          "/org/freedesktop/portal/desktop/request/" +
            QDBusConnection::sessionBus().baseService().remove(':').replace('.','_') +
            "/" + token,
          QDBusConnection::sessionBus());

        QEventLoop loop;
        const auto gotSignal = [&p, &loop](uint status, const QVariantMap& map) {
            if (status == 0) {
                // Parse this as URI to handle unicode properly
                QUrl uri = map.value("uri").toString();
                QString uriString = uri.toLocalFile();
                p = QPixmap(uriString);
                p.setDevicePixelRatio(qApp->devicePixelRatio());
                QFile imgFile(uriString);
                imgFile.remove();
            }
            loop.quit();
        };

        // prevent racy situations and listen before calling screenshot
        QMetaObject::Connection conn = QObject::connect(
          request, &org::freedesktop::portal::Request::Response, gotSignal);

        screenshotInterface.call(
          QStringLiteral("Screenshot"),
          "",
          QMap<QString, QVariant>({ { "handle_token", QVariant(token) },
                                    { "interactive", QVariant(false) } }));

        loop.exec();
        QObject::disconnect(conn);
        request->Close().waitForFinished();
        request->deleteLater();

        if (p.isNull()) {
            ok = false;
        }
        return p;
    } else
#endif
        return screen->grabWindow(0, geom.x(), geom.y(), geom.width(), geom.height());
}

void MainWindow::parseQrImage(const QPixmap *image)
{
    const QVector<QString> texts = QrDecoder().decode(image->toImage().convertToFormat(QImage::Format_Grayscale8));
    if (texts.isEmpty()) {
        MessageBoxInfo(software_name, tr("QR Code not found"));
    } else {
        for (const QString &text : texts) {
            MW_show_log("QR Code Result:\n" + text);
            Subscription::groupUpdater->AsyncUpdate(text);
        }
    }
}

void MainWindow::on_menu_scan_qr_triggered() {
    hide();
    QThread::sleep(1);

    bool ok = true;
    QPixmap qpx(grabScreen(QGuiApplication::primaryScreen(), ok));

    show();
    if (ok) {
        parseQrImage(&qpx);
    }
    else {
        MessageBoxInfo(software_name, tr("Unable to capture screen"));
    }
}

void MainWindow::on_menu_clear_test_result_triggered() {
    auto entIDs = Configs::dataManager->groupsRepo->CurrentGroup()->Profiles();
    auto ents = Configs::dataManager->profilesRepo->GetProfileBatch(entIDs);
    if (ents.empty()) return;
    for (const auto &ent: ents) {
        ent->ClearTestResults();
    }
    Configs::dataManager->profilesRepo->ClearTestMarkersBatch(entIDs);
    Configs::dataManager->profilesRepo->SaveBatch(ents);
    if (auto group = Configs::dataManager->groupsRepo->GetGroup(ents.first()->gid); group &&
        group->calculated_column_width.size() > ProfilesTableModel::ColTestResult)
        group->calculated_column_width[ProfilesTableModel::ColTestResult] = 0;
    refresh_proxy_list();
}

void MainWindow::on_menu_select_all_triggered() {
    if (ui->masterLogBrowser->hasFocus()) {
        ui->masterLogBrowser->selectAll();
        return;
    }
    ui->profilesTableView->selectAll();
}

void MainWindow::on_menu_update_subscription_triggered() {
    auto group = Configs::dataManager->groupsRepo->CurrentGroup();
    if (group->url.isEmpty()) return;
    if (mw_sub_updating) return;
    mw_sub_updating = true;
    Subscription::groupUpdater->AsyncUpdate(group->url, group->id, [&] { mw_sub_updating = false; }, true);
}

void MainWindow::on_menu_remove_unavailable_triggered() {
    clearUnavailableProfiles();
}

void MainWindow::on_menu_remove_invalid_triggered() {
    runOnNewThread([=, this] {
        const auto currentGroup = Configs::dataManager->groupsRepo->CurrentGroup();
        if (currentGroup == nullptr) return;

        // One snapshot determines both the work items and the latch count. Reading Profiles()
        // twice allowed a concurrent update to make the wait finish early (leaving workers with
        // references to destroyed locals) or never finish at all.
        const auto profileIDs = currentGroup->Profiles();
        if (profileIDs.isEmpty()) return;

        QList<int> outDelIds;
        QList<std::shared_ptr<Configs::Profile>> outDel;
        QMutex access;
        QSemaphore done;
        for (const auto profileID : profileIDs) {
            const auto profile = Configs::dataManager->profilesRepo->GetProfile(profileID);
            parallelCoreCallPool->start([&, profile, profileID] {
                const QSemaphoreReleaser releaser(done);
                // A stale group entry has no Profile to validate, but is still invalid and must
                // be removable instead of crashing IsValid()/the confirmation renderer.
                if (profile != nullptr && IsValid(profile)) return;
                QMutexLocker locker(&access);
                outDelIds += profileID;
                if (profile != nullptr) outDel += profile;
            });
        }
        // QSemaphore is explicitly designed for cross-thread signalling. The previous QMutex
        // was locked by this thread and unlocked by pool threads, which is undefined behaviour.
        done.acquire(profileIDs.size());

        int removeDisplayCount = 0;
        QString removeDisplay;
        for (const auto &ent : outDel) {
            if (ent->outbound == nullptr) continue;
            removeDisplay += ent->outbound->DisplayTypeAndName() + "\n";
            if (++removeDisplayCount == removeListPreviewLimit) {
                removeDisplay += "...";
                break;
            }
        }

        runOnUiThread([=, this] {
            if (!outDelIds.empty() &&
                (Configs::dataManager->settingsRepo->skip_delete_confirmation ||
                 QMessageBox::question(this, tr("Confirmation"),
                                       tr("Remove %1 Invalid item(s) ?").arg(outDelIds.length()) + "\n" + removeDisplay) ==
                     QMessageBox::StandardButton::Yes)) {
                auto delIds = outDelIds;
                Configs::dataManager->profilesRepo->BatchDeleteProfiles(delIds, true);
                refresh_proxy_list({}, true, RefreshAnchor::Removal);
            }
        });
    });
}

void MainWindow::on_menu_remove_insecure_triggered() {
    auto currentGroup = Configs::dataManager->groupsRepo->CurrentGroup();
    if (currentGroup == nullptr) return;
    auto profiles = Configs::dataManager->profilesRepo->GetProfileBatch(currentGroup->Profiles());

    QList<int> del_ids;
    QString remove_display;
    int remove_display_count = 0;
    for (const auto& profile : profiles) {
        if (!profile || !profile->outbound) continue;
        // Configs of unknown security (e.g. unparseable custom ones) are spared.
        if (!profile->outbound->GetSecurity().isDangerous()) continue;
        del_ids += profile->id;
        if (remove_display_count < removeListPreviewLimit) {
            remove_display += profile->outbound->DisplayTypeAndName() + "\n";
            if (++remove_display_count == removeListPreviewLimit) remove_display += "...";
        }
    }

    if (del_ids.isEmpty()) {
        QMessageBox::information(this, tr("Remove Insecure Configs"), tr("No insecure configs found."));
        return;
    }
    if (Configs::dataManager->settingsRepo->skip_delete_confirmation ||
        QMessageBox::question(this, tr("Confirmation"),
            tr("Remove %1 insecure config(s)?").arg(del_ids.length()) + "\n" + remove_display) == QMessageBox::StandardButton::Yes) {
        Configs::dataManager->profilesRepo->BatchDeleteProfiles(del_ids, true);
        refresh_proxy_list({}, true, RefreshAnchor::Removal);
    }
}

void MainWindow::on_menu_resolve_selected_triggered() {
    auto profiles = get_now_selected_list();
    if (profiles.isEmpty()) return;

    if (mw_sub_updating) return;
    mw_sub_updating = true;
    Configs::dataManager->settingsRepo->resolve_count = profiles.count();

    auto ents = Configs::dataManager->profilesRepo->GetProfileBatch(profiles);
    for (const auto &profile: ents) {
        profile->outbound->ResolveDomainToIP([=,this] {
            Configs::dataManager->profilesRepo->Save(profile);
            refresh_proxy_list({profile->id});
            if (--Configs::dataManager->settingsRepo->resolve_count != 0) return;
            mw_sub_updating = false;
        });
    }
}

void MainWindow::on_menu_resolve_domain_triggered() {
    auto currGroup = Configs::dataManager->groupsRepo->GetGroup(Configs::dataManager->settingsRepo->current_group);
    if (currGroup == nullptr) return;

    auto profiles = currGroup->Profiles();
    if (profiles.isEmpty()) return;

    if (QMessageBox::question(this,
                              tr("Confirmation"),
                              tr("Replace domain server addresses with their resolved IPs?")) != QMessageBox::StandardButton::Yes) {
        return;
    }
    if (mw_sub_updating) return;
    mw_sub_updating = true;
    Configs::dataManager->settingsRepo->resolve_count = profiles.count();

    for (const auto id: profiles) {
        auto profile = Configs::dataManager->profilesRepo->GetProfile(id);
        profile->outbound->ResolveDomainToIP([=,this] {
            Configs::dataManager->profilesRepo->Save(profile);
            refresh_proxy_list({profile->id});
            if (--Configs::dataManager->settingsRepo->resolve_count != 0) return;
            mw_sub_updating = false;
        });
    }
}

void MainWindow::on_profilesTableView_customContextMenuRequested(const QPoint &pos) {
    ui->menu_server->popup(ui->profilesTableView->viewport()->mapToGlobal(pos));
}

QList<int> MainWindow::get_now_selected_list() {
    QList<int> list;
    if (!profilesTableModel) return list;
    QModelIndexList indices = ui->profilesTableView->selectionModel()->selectedRows(0);
    for (const QModelIndex &idx : indices) {
        list << idx.data(ProfilesTableModel::ProfileIdRole).toInt();
    }
    return list;
}

QList<int> MainWindow::get_selected_or_group() {
    auto selected_or_group = ui->menu_server->property("selected_or_group").toInt();
    QList<int> profileIDs;
    if (selected_or_group > 0) {
        profileIDs = get_now_selected_list();
        if (profileIDs.isEmpty() && selected_or_group == 2) profileIDs = Configs::dataManager->groupsRepo->CurrentGroup()->Profiles();
    } else {
        profileIDs = Configs::dataManager->groupsRepo->CurrentGroup()->Profiles();
    }
    return profileIDs;
}

void MainWindow::saveProfileFocusState() {
    auto group = Configs::dataManager->groupsRepo->CurrentGroup();
    if (group == nullptr) return;

    if (!profilesTableModel) return;

    // hasFocus() is false when the header's filter fields hold the caret, which is
    // what keeps restore from stealing it back mid-keystroke.
    m_profilesTableHadFocus = ui->profilesTableView->hasFocus();
    m_profilesScrollValue = ui->profilesTableView->verticalScrollBar()->value();

    QModelIndexList indices = ui->profilesTableView->selectionModel()->selectedRows(0);
    group->selectedProfilesIdIdxPairs.clear();

    for (const QModelIndex &idx : indices) {
        group->selectedProfilesIdIdxPairs << std::make_pair(idx.data(ProfilesTableModel::ProfileIdRole).toInt(), idx.row());
    }
}

void MainWindow::restoreProfileFocusState(RefreshAnchor anchor) {
    auto group = Configs::dataManager->groupsRepo->CurrentGroup();
    if (group == nullptr || !profilesTableModel) return;

    auto *view = ui->profilesTableView;
    // show_group() skips the save and restores scroll itself from scroll_last_profile.
    const bool restoreViewport = !Configs::dataManager->settingsRepo->refreshing_group;

    if (restoreViewport && m_profilesTableHadFocus) view->setFocus();

    QList<int> newIndexes;
    for (auto &id: group->selectedProfilesIdIdxPairs | std::views::keys) {
        if (auto sourceRow = profilesTableModel->indexOfProfile(id); sourceRow != -1) {
            if (auto newIdx = profilesFilterModel->toProxyRow(sourceRow); newIdx != -1) newIndexes << newIdx;
        }
    }

    if (!newIndexes.isEmpty()) {
        selectProfileRows(newIndexes);
    } else if (anchor == RefreshAnchor::Removal && !group->selectedProfilesIdIdxPairs.isEmpty()) {
        // Rows arrive in selection order, so the topmost one is the smallest, not the first.
        int desiredIndex = std::ranges::min(group->selectedProfilesIdIdxPairs | std::views::values);
        desiredIndex = std::min(desiredIndex, profilesFilterModel->rowCount() - 1);
        if (desiredIndex >= 0) selectProfileRows({desiredIndex});
    }

    if (restoreViewport) view->verticalScrollBar()->setValue(m_profilesScrollValue);
}

void MainWindow::selectProfileRows(const QList<int> &rows) {
    if (rows.isEmpty() || !profilesFilterModel) return;

    auto *view = ui->profilesTableView;
    // setCurrentIndex() scrolls the current row into sight unless autoScroll is off.
    const bool autoScroll = view->hasAutoScroll();
    view->setAutoScroll(false);

    QItemSelection selection;
    for (int row : rows) {
        QModelIndex left  = profilesFilterModel->index(row, 0);
        QModelIndex right = profilesFilterModel->index(row, profilesFilterModel->columnCount() - 1);
        selection.select(left, right);
    }
    view->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    view->selectionModel()->setCurrentIndex(profilesFilterModel->index(rows.first(), 0), QItemSelectionModel::NoUpdate);

    view->setAutoScroll(autoScroll);
}

void MainWindow::focusProfilesTable(bool selectFirst) {
    auto *view = ui->profilesTableView;
    view->setFocus();
    if (!selectFirst || !profilesFilterModel || profilesFilterModel->rowCount() == 0) return;
    selectProfileRows({0});
    // selectProfileRows() suppresses auto-scroll; here the move is deliberate.
    view->scrollToTop();
}

void MainWindow::clearUnavailableProfiles(bool confirm, QList<int> profileIDs) {
    QList<int> del_ids;
    int remove_display_count = 0;
    QString remove_display;

    auto group = Configs::dataManager->groupsRepo->CurrentGroup();
    if (!group) return;

    if (profileIDs.isEmpty()) profileIDs = group->Profiles();

    auto profiles = Configs::dataManager->profilesRepo->GetProfileBatch(profileIDs);
    for (const auto &profile: profiles) {
        if (profile->latency < 0) {
            del_ids += profile->id;
            if (++remove_display_count == removeListPreviewLimit) {
                remove_display += "...";
            }else if (remove_display_count < removeListPreviewLimit) remove_display += profile->outbound->DisplayTypeAndName() + "\n";
        }
    }

    // v2: subscription blacklist. `alsoBlacklist` is decided by the checkbox in
    // the confirmation dialog below and therefore stays false on the paths that
    // never show one - which is the point: `auto_clear_unavailable` prunes on a
    // timer with nothing to confirm, and automatic pruning must not ban.
    auto clearFunc = [&, this](bool alsoBlacklist) {
        if (alsoBlacklist) blacklist_profiles(group, del_ids, tr("unavailable"), QStringLiteral("manual"));
        Configs::dataManager->profilesRepo->BatchDeleteProfiles(del_ids);
        refresh_proxy_list({}, true, RefreshAnchor::Removal);
    };

    if (!del_ids.isEmpty()) {
        if (confirm && !Configs::dataManager->settingsRepo->skip_delete_confirmation) {
            QMessageBox box(QMessageBox::Question, tr("Confirmation"),
                            tr("Remove %1 Unavailable item(s) ?").arg(del_ids.length()) + "\n" + remove_display,
                            QMessageBox::Yes | QMessageBox::No, this);
            QCheckBox* alsoBlacklist = nullptr;
            // Only offered where it can mean anything: a group with no URL has no
            // remote to refuse the server the next time round.
            if (!group->url.isEmpty()) {
                alsoBlacklist = new QCheckBox(tr("and blacklist them in this subscription"), &box);
                alsoBlacklist->setToolTip(
                    tr("Banned servers are struck out of the next update of this subscription instead of "
                       "coming back. The list is in the group's settings, under \"Blacklist…\"."));
                alsoBlacklist->setChecked(Configs::dataManager->settingsRepo->blacklist_on_remove_unavailable);
                box.setCheckBox(alsoBlacklist);
            }
            if (box.exec() == QMessageBox::Yes) {
                const bool banThem = alsoBlacklist != nullptr && alsoBlacklist->isChecked();
                if (alsoBlacklist != nullptr &&
                    Configs::dataManager->settingsRepo->blacklist_on_remove_unavailable != banThem) {
                    Configs::dataManager->settingsRepo->blacklist_on_remove_unavailable = banThem;
                    Configs::dataManager->settingsRepo->Save();
                }
                clearFunc(banThem);
            }
        } else {
            clearFunc(false);
        }
    }
}
