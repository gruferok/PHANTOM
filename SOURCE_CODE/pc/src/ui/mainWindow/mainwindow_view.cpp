#include "include/ui/mainwindow.h"
#include "NkrVersion.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QHeaderView>
#include <QPushButton>
#include <QScrollBar>

#include "include/global/Logger.hpp"
#include <QTimer>
#include <QToolButton>

#include "include/ui/mainWindow/TestRunner.h"

#include "include/api/RPC.h"
#include "include/database/GroupsRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/stats/autoselector/AutoSelectorMonitor.hpp"
#include "include/ui/setting/Icon.hpp"
#include "include/ui/stats/dialog_auto_selector.h"
#include "include/ui/utils/ProfilesTableFilterHeader.h"
#include "include/ui/utils/ProfilesQuickFilterBar.h"
#include "include/ui/utils/ProfilesTableModel.h"
#include "include/ui/widget/StartStopButton.hpp"

void MainWindow::applyTopBarMetrics() {
    // Give the menu toolButtons a uniform width (the widest one's) so the top
    // bar reads as an even row. The start/stop button keeps its own square size.
    const QList<QToolButton*> menuButtons = {
        ui->toolButton_program, ui->toolButton_preferences, ui->toolButton_testing,
        ui->toolButton_routing, ui->toolButton_tools,
    };
    // Drop the previous run's floor first: a stale minimum would otherwise be
    // baked into minimumSizeHint() below and never shrink back.
    for (auto* b : menuButtons) b->setMinimumWidth(0);

    // Content width only: the chevron already clears the label via ::menu-indicator, so
    // reserving arrow padding would widen all five for a gap only the widest needs.
    int uniformButtonWidth = 0;
    for (auto* b : menuButtons) {
        b->ensurePolished();
        uniformButtonWidth = qMax(uniformButtonWidth, b->sizeHint().width());
    }
    for (auto* b : menuButtons) b->setMinimumWidth(uniformButtonWidth);

    // Translated labels (RU runs ~2x English) outgrow the designed 800x600 floor and
    // clip the widgets after it, so follow what the layout actually needs (#1665).
    const QSize contentMin = minimumSizeHint();
    setMinimumSize(qMax(designMinimumSize.width(), contentMin.width()),
                   qMax(designMinimumSize.height(), contentMin.height()));

    syncTabCornerButton();
}

void MainWindow::syncTabCornerButton() {
    if (tabCornerFilter == nullptr) return;

    // A corner widget shares the tab bar's row, but nothing shrinks it to fit:
    // whatever it asks for it gets, and the excess is simply painted past the
    // row and over the panel below - here, across the profile table's header,
    // cutting its top border. The theme is what makes it ask for too much,
    // since a tool button's padding and minimum height come to more than a tab's.
    // So take the height from the bar itself rather than from any hint.
    const int barHeight = tabCornerFilter->parentWidget() == nullptr
                              ? 0
                              : ui->tabWidget->tabBar()->sizeHint().height();
    // Zero means the bar has no tabs yet, which happens on the first pass
    // through setup. Leaving the button alone until there is a height to copy
    // is right: this runs again once the groups are in.
    if (barHeight <= 0) return;

    tabCornerFilter->setFixedHeight(barHeight);
    // The icon is a 512px source, so it is whatever it is told to be. Leave a
    // couple of pixels inside the border rather than filling the button edge to
    // edge, and never go below a size the funnel is still recognisable at.
    tabCornerFilter->setIconSize(QSize(qMax(12, barHeight - 8), qMax(12, barHeight - 8)));
}

void MainWindow::UpdateDataView(bool force)
{
    const auto now = QDateTime::currentMSecsSinceEpoch();
    if (!force && now - lastUpdatedMs.load() < 100)
    {
        return;
    }
    auto html = dataViewHtmlGenerator_.buildHtml();
    runOnUiThread([=, this] {
        ui->data_view->setHtml(html);
    }, true);
    lastUpdatedMs.store(QDateTime::currentMSecsSinceEpoch());
}

void MainWindow::setDownloadReport(const DownloadProgressReport& report, bool show)
{
    dataViewHtmlGenerator_.setDownloadReport(report, show);
}

void MainWindow::refresh_auto_selector_view()
{
    const auto view = Stats::autoSelectorMonitor->Snapshot();
    dataViewHtmlGenerator_.setAutoSelectorStatus(view.valid ? view.summary() : QString(),
                                                 view.valid ? view.detail() : QString());
    // The Tools entry only makes sense while a selector is actually running.
    ui->actionAuto_Selector->setVisible(view.valid);
    UpdateDataView();
    if (m_autoSelectorDialog != nullptr) m_autoSelectorDialog->refresh();
}

void MainWindow::updateLogFilterFields() {
    QMutexLocker locker(&logMutex);
    includeKeywords.clear();
    excludeKeywords.clear();
    for (const auto& inKeyword : Configs::dataManager->settingsRepo->log_include_keyword) includeKeywords.append(inKeyword);
    for (const auto& exKeyword : Configs::dataManager->settingsRepo->log_exclude_keyword) excludeKeywords.append(exKeyword);
    includeCombined.setPattern(Configs::dataManager->settingsRepo->log_include_regex.join("|"));
    excludeCombined.setPattern(Configs::dataManager->settingsRepo->log_exclude_regex.join("|"));
    includeCombined.optimize();
    excludeCombined.optimize();
}

void MainWindow::applyProfileFilters()
{
    if (!profilesFilterModel) return;
    profilesFilterModel->setFilters(m_profileFilterState);
    refreshQuickFilterBarMeta();
    refresh_proxy_list_column_size();
}

void MainWindow::refreshQuickFilterBarMeta() {
    if (!m_quickFilterBar) return;
    if (profilesTableModel) {
        m_quickFilterBar->setCountries(profilesTableModel->availableCountries());
        m_quickFilterBar->setSources(profilesTableModel->availableSources());
    }
    const int shown = profilesFilterModel ? profilesFilterModel->rowCount() : 0;
    const int total = profilesTableModel ? profilesTableModel->rowCount() : 0;
    m_quickFilterBar->setCounts(shown, total);
}

void MainWindow::refresh_status(const QString &traffic_update) {
    const auto* settings = Configs::dataManager->settingsRepo.get();

    auto refresh_speed_label = [=,this] {
        if (settings->disable_traffic_stats) {
            ui->label_speed->setText("");
        }
        else if (traffic_update_cache == "") {
            ui->label_speed->setText(QObject::tr("Proxy: %1\nDirect: %2").arg("", ""));
        } else {
            ui->label_speed->setText(traffic_update_cache);
        }
    };

    // From TrafficLooper
    if (!traffic_update.isEmpty() && !settings->disable_traffic_stats) {
        traffic_update_cache = traffic_update;
        if (traffic_update == "STOP") {
            traffic_update_cache = "";
        } else {
            refresh_speed_label();
            return;
        }
    }

    refresh_speed_label();

    // From UI
    QString group_name;
    if (running != nullptr) {
        auto group = Configs::dataManager->groupsRepo->GetGroup(running->gid);
        if (group != nullptr) group_name = group->name;
    }

    if (QDateTime::currentSecsSinceEpoch() - last_test_time > 2) {
        QString runningLabelText;
        if (running) {
            runningLabelText = QString("[%1] %2").arg(group_name, running->outbound->DisplayName());
            if (!running->runningCountryInfo.isEmpty()) {
                runningLabelText += "\n" + running->runningCountryInfo;
            }
        } else {
            runningLabelText = tr("Not Running");
        }
        ui->label_running->setText(runningLabelText);
    }
    //
    const auto display_socks = DisplayAddress(settings->inbound_address, settings->inbound_socks_port);
    const auto inbound_disabled = settings->disable_mixed_inbound;
    const auto inbound_txt = QString("Mixed: %1").arg(inbound_disabled ? "Disabled" : display_socks);
    ui->label_inbound->setText(inbound_txt);
    //
    ui->checkBox_VPN->setChecked(settings->spmode_vpn);
    ui->checkBox_SystemProxy->setChecked(settings->spmode_system_proxy);
    // Enabled exactly while there is something to stop. Driven from here rather
    // than from each starting point: this runs on the status tick, so a run that
    // ends on its own turns the button off too.
    const bool anyTesting = (testRunner != nullptr && testRunner->isRunning()) ||
                            pipeline_is_running() || pool_is_running();
    const bool anyPaused = (testRunner != nullptr && testRunner->isPaused()) ||
                           pipeline_is_paused() || pool_is_paused();
    if (stop_testing_button != nullptr) {
        stop_testing_button->setEnabled(anyTesting);
    }
    if (pause_testing_button != nullptr) {
        pause_testing_button->setEnabled(anyTesting);
        pause_testing_button->setText(anyPaused ? ui->menu_resume_testing->text()
                                                : ui->menu_pause_testing->text());
    }
    if (select_mode) {
        ui->label_running->setText(tr("Select") + " *");
        ui->label_running->setToolTip(tr("Select mode, double-click or press Enter to select a profile, press ESC to exit."));
    } else {
        ui->label_running->setToolTip({});
    }

    const auto route = Configs::dataManager->routesRepo->GetRouteProfile(settings->current_route_id);
    const QString activeRouteName = (route && route->name != "Default") ? route->name : "";

    auto make_title = [=,this](bool isTray) {
        QStringList tt;
        if (!isTray && Configs::IsAdmin()) tt << "[Admin]";
        if (select_mode) tt << "[" + tr("Select") + "]";
        if (!title_error.isEmpty()) tt << "[" + title_error + "]";
        if (settings->spmode_vpn && !settings->spmode_system_proxy) tt << "[Tun]";
        if (!settings->spmode_vpn && settings->spmode_system_proxy) tt << "[" + tr("System Proxy") + "]";
        if (settings->spmode_vpn && settings->spmode_system_proxy) tt << "[Tun+" + tr("System Proxy") + "]";
        tt << software_name;
        if (!isTray) tt << QString(NKR_VERSION);
        if (!activeRouteName.isEmpty()) {
            tt << "[" + activeRouteName + "]";
        }
        if (running != nullptr) {
            tt << running->outbound->DisplayTypeAndName() + "@" + group_name;
            if (!running->runningCountryInfo.isEmpty()) {
                tt << running->runningCountryInfo;
            }
        }
        return tt.join(isTray ? "\n" : " ");
    };

    auto icon_status_new = Icon::NONE;

    if (running != nullptr) {
        if (settings->spmode_vpn) {
            icon_status_new = Icon::VPN;
        } else if (settings->system_dns_set && settings->spmode_system_proxy) {
            icon_status_new = Icon::SYSTEM_PROXY_DNS;
        } else if (settings->system_dns_set) {
            icon_status_new = Icon::DNS;
        } else if (settings->spmode_system_proxy) {
            icon_status_new = Icon::SYSTEM_PROXY;
        } else {
            icon_status_new = Icon::RUNNING;
        }
    }

    // refresh title & window icon
    setWindowTitle(make_title(false));
    if (icon_status_new != icon_status) QApplication::setWindowIcon(GetTrayIcon(icon_status_new));

    // refresh tray
    if (tray != nullptr) {
        tray->setToolTip(make_title(true));
        if (icon_status_new != icon_status) tray->setIcon(Icon::GetTrayIcon(icon_status_new));
    }

    icon_status = icon_status_new;

    refresh_startstop_button();
}

void MainWindow::refresh_startstop_button() {
    auto *btn = ui->toolButton_startstop;
    if (btn == nullptr) return;

    const auto &settings = Configs::dataManager->settingsRepo;

    // Ring colour reflects the active proxy mode (mirrors the tray-icon logic
    // above); it only shows while running.
    auto mode = StartStopButton::Mode::Off;
    if (running != nullptr) {
        if (settings->spmode_vpn) mode = StartStopButton::Mode::Tun;
        else if (settings->system_dns_set && settings->spmode_system_proxy) mode = StartStopButton::Mode::SystemProxyDns;
        else if (settings->system_dns_set) mode = StartStopButton::Mode::Dns;
        else if (settings->spmode_system_proxy) mode = StartStopButton::Mode::SystemProxy;
        else mode = StartStopButton::Mode::Core;
    }
    btn->setMode(mode);

    StartStopButton::State state;
    if (m_profileConnecting) state = StartStopButton::State::Connecting;
    else if (m_profileDisconnecting) state = StartStopButton::State::Disconnecting;
    else if (running != nullptr) state = StartStopButton::State::Running;
    else if (get_profile_to_start() >= 0) state = StartStopButton::State::Idle;
    else state = StartStopButton::State::Disabled;
    btn->setState(state);
}

void MainWindow::update_traffic_graph(int proxyDl, int proxyUp, int directDl, int directUp)
{
    if (speedChartWidget) {
        QMap<SpeedWidget::GraphType, long> pointData;
        pointData[SpeedWidget::OUTBOUND_PROXY_UP] = proxyUp;
        pointData[SpeedWidget::OUTBOUND_PROXY_DOWN] = proxyDl;
        pointData[SpeedWidget::OUTBOUND_DIRECT_UP] = directUp;
        pointData[SpeedWidget::OUTBOUND_DIRECT_DOWN] = directDl;

        speedChartWidget->AddPointData(pointData);
    }
}

void MainWindow::refresh_proxy_list_column_size() {
    const auto group = Configs::dataManager->groupsRepo->CurrentGroup();
    if (!group || !ui->profilesTableView->isVisible()) return;

    auto *hHeader = dynamic_cast<ProfilesTableFilterHeader*>(ui->profilesTableView->horizontalHeader());
    QTimer::singleShot(0, ui->profilesTableView, [=, this]() {
        // Stop the resizeSection / scrollbar-policy changes below from re-entering
        // this routine via the vertical scrollbar's valueChanged signal.
        if (m_adjustingColumns) return;
        m_adjustingColumns = true;
        QScrollBar *vBar = ui->profilesTableView->verticalScrollBar();
        const bool vBarBlocked = vBar->blockSignals(true);
        hHeader->blockSignals(true);
        constexpr int columnCount = ProfilesTableModel::ColumnCount;
        // Widths saved before the column set last changed no longer line up with
        // the header, so fall back to auto-sizing instead of indexing past the end.
        if (!group->column_width.isEmpty() && group->column_width.size() != columnCount) {
            group->column_width.clear();
        }
        if (group->column_width.isEmpty()) {
            hHeader->setMinimumSectionSize(52);
            for (int i = 0; i < columnCount; i++) {
                hHeader->setSectionResizeMode(i, QHeaderView::ResizeToContents);
            }
            const QHash<int, int> minWidths = {
                {ProfilesTableModel::ColType, 76},
                {ProfilesTableModel::ColAddress, 165},
                {ProfilesTableModel::ColName, 185},
                {ProfilesTableModel::ColTestResult, 130},
                {ProfilesTableModel::ColTraffic, 92},
                {ProfilesTableModel::ColSource, 130},
                {ProfilesTableModel::ColTestMarkers, 140},
                {ProfilesTableModel::ColCountry, 72},
                {ProfilesTableModel::ColCompliance, 68},
                {ProfilesTableModel::ColPing, 74},
                {ProfilesTableModel::ColChain, 78},
                {ProfilesTableModel::ColDownload, 86},
                {ProfilesTableModel::ColUpload, 86},
                {ProfilesTableModel::ColServices, 96},
            };
            group->clearCalculatedColumnWidth();
            int totalWidth = 0;
            QList<int> widths;
            widths.reserve(columnCount);
            for (int i = 0; i < columnCount; i++) {
                int w = qMax(hHeader->sectionSize(i), minWidths.value(i, 64));
                if (i != ProfilesTableModel::ColAddress && i != ProfilesTableModel::ColName &&
                    group->calculated_column_width.size() > i &&
                    group->calculated_column_width[i] > w) {
                    w = group->calculated_column_width[i];
                }
                if (i == ProfilesTableModel::ColAddress) w = qMin(w, 260);
                if (i == ProfilesTableModel::ColName) w = qMin(w, 300);
                widths.append(w);
                totalWidth += w;
            }
            const int avail = ui->profilesTableView->viewport()->width();
            if (avail > totalWidth) {
                const int extra = avail - totalWidth;
                widths[ProfilesTableModel::ColAddress] += extra / 2;
                widths[ProfilesTableModel::ColName] += extra - (extra / 2);
                ui->profilesTableView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            } else {
                ui->profilesTableView->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
            }
            for (int i = 0; i < columnCount; i++) {
                hHeader->setSectionResizeMode(i, QHeaderView::Interactive);
                hHeader->resizeSection(i, widths[i]);
                group->calculated_column_width << widths[i];
            }
        } else {
            group->clearCalculatedColumnWidth();
            for (int i = 0; i < columnCount; i++) {
                hHeader->setSectionResizeMode(i, QHeaderView::Interactive);
                hHeader->resizeSection(i, group->column_width.at(i));
            }
            ui->profilesTableView->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        }
        hHeader->adjustPositions();
        hHeader->blockSignals(false);
        vBar->blockSignals(vBarBlocked);
        m_adjustingColumns = false;
    });
}

void MainWindow::refresh_proxy_list(const QList<int>& ids, bool mayNeedReset, RefreshAnchor anchor) {
    QElapsedTimer timer;
    timer.start();
    if (!Configs::dataManager->settingsRepo->refreshing_group) saveProfileFocusState();
    refresh_proxy_list_impl(ids, mayNeedReset);
    if (mayNeedReset) restoreProfileFocusState(anchor);
    // A whole-group refresh of the pool is the suspect for a save that froze the
    // window for minutes; anything over a second earns a line in the log.
    if (const qint64 ms = timer.elapsed(); ms > 1000) {
        const auto group = Configs::dataManager->groupsRepo->CurrentGroup();
        const QString scope = ids.isEmpty() ? QString(mayNeedReset ? "whole group, reset allowed" : "whole group, no reset")
                                            : QString("%1 row(s)").arg(ids.size());
        LOG_WARN(QString("profile list refresh took %1 ms (group %2, %3 rows, %4)")
                     .arg(ms).arg(group ? group->id : -1).arg(group ? group->Profiles().size() : 0).arg(scope));
    }
}

void MainWindow::refresh_proxy_list_impl(const QList<int>& ids, bool mayNeedReset) {
    const auto currentGroup = Configs::dataManager->groupsRepo->CurrentGroup();
    if (currentGroup == nullptr)
    {
        MW_show_log("Could not find current group!");
        return;
    }
    // refresh data
    refresh_proxy_list_impl_refresh_data(ids, mayNeedReset);
    // now refresh column sizes
    refresh_proxy_list_column_size();
}

void MainWindow::refresh_proxy_list_impl_refresh_data(const QList<int>& ids, bool mayNeedReset) {
    const auto currentGroup = Configs::dataManager->groupsRepo->CurrentGroup();
    if (currentGroup == nullptr) return;
    // The model holds the group in full; the proxy decides what is on screen.
    if (!ids.isEmpty()) {
        for (auto id:ids) profilesTableModel->refreshProfileId(id);
    } else {
        profilesTableModel->refreshTable(currentGroup->Profiles(), mayNeedReset);
    }
    refreshQuickFilterBarMeta();
}

// Owns no test session, so unlike the group sweeps it stays out of TestRunner.
void MainWindow::url_test_current() {
    last_test_time = QDateTime::currentSecsSinceEpoch();
    ui->label_running->setText(tr("Testing"));

    runOnNewThread([=,this] {
        libcore::TestReq req;
        req.test_current = true;
        req.url = Configs::dataManager->settingsRepo->test_latency_url.toStdString();

        bool rpcOK;
        auto result = API::defaultClient->Test(&rpcOK, req);
        if (!rpcOK || result.results.empty()) return;

        auto latency = result.results[0].latency_ms.value();
        last_test_time = QDateTime::currentSecsSinceEpoch();

        runOnUiThread([=,this] {
            if (!result.results[0].error.value().empty()) {
                MW_show_log(QString("UrlTest error: %1").arg(QString::fromStdString(result.results[0].error.value())));
            }
            if (latency <= 0) {
                ui->label_running->setText(tr("Test Result") + ": " + tr("Unavailable"));
            } else if (latency > 0) {
                ui->label_running->setText(tr("Test Result") + ": " + QString("%1 ms").arg(latency));
            }
        });
    });
}
