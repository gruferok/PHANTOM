#pragma once

#include <QMainWindow>
#include <include/global/HTTPRequestHelper.hpp>
#ifndef Q_MOC_RUN
#include <core/server/gen/libcore.pb.h>
#endif

#include "include/global/Configs.hpp"
#include "include/configs/generate.h"
#include "include/testing/SchedulePolicy.h"
#include "include/stats/connections/connectionLister.hpp"
#include "3rdparty/qv2ray/v2/ui/widgets/speedchart/SpeedWidget.hpp"
#include "include/database/entities/Profile.h"
#ifdef Q_OS_LINUX
#include <QtDBus>
#endif

#ifndef MW_INTERFACE

#include <QKeyEvent>
#include <QSystemTrayIcon>
#include <QPointer>
#include <QTimer>
#include <QElapsedTimer>
#include <QQueue>
#include <QWaitCondition>
#include <QProcess>
#include <QTextDocument>
#include <QShortcut>
#include <QKeySequence>
#include <QSet>
#include <QCheckBox>
#include <QLabel>
#include <QSemaphore>
#include <QMutex>
#include <QThreadPool>
#include <QLocalServer>
#include <QLocalSocket>

#include "group/GroupSort.hpp"
#include "include/global/GuiUtils.hpp"
#include "include/ui/utils/DataViewHtmlGenerator.h"
#include "include/ui/utils/ProfilesFilterProxyModel.h"
#include "include/ui/utils/ProfilesTableModel.h"
#include "ui_mainwindow.h"

#endif

namespace Configs_sys {
    class CoreProcess;
}

class TrayProfileSelector;
class TestRunner;
class ProfilesQuickFilterBar;
namespace Sync {
    class LanSyncService;
}
class QToolButton;
class QPushButton;

namespace Configs {
    class Group;
}

namespace Qv2ray::ui { class SyntaxHighlighter; }

QT_BEGIN_NAMESPACE
namespace Ui {
    class MainWindow;
}
QT_END_NAMESPACE

enum class RefreshAnchor {
    KeepPlace,
    Removal,
};

// v2: hot swap (docs/superpowers/specs/2026-09-14-hot-swap-design.md, 3.4/3.6)
// What SwapEligibility decided about replacing the running build with a new one.
struct SwapPlan {
    // Empty means the new build can be applied by retargeting slots. Otherwise it
    // names the first section that differs, for the "[swap] full restart needed"
    // line.
    QString blocker;
    // Phase B: these rule arrays have to be put in place with ReplaceRules before
    // the slots move. Empty when the rules are unchanged (or when the core has no
    // phase B, in which case a difference lands in `blocker` instead).
    QString routeRulesJson;
    QString dnsRulesJson;

    [[nodiscard]] bool hot() const { return blocker.isEmpty(); }
    [[nodiscard]] bool needsRuleReplacement() const { return !routeRulesJson.isEmpty() || !dnsRulesJson.isEmpty(); }
};

// v2: hot swap — how a switch ended, decided off the UI thread and acted on once
// the start lock is free again.
enum class SwapOutcome {
    Applied,        // the new generation carries the traffic
    RestartNeeded,  // the core could not take it this way; restart the instance
    Kept,           // nothing changed and the old generation still works
};

enum class ExitReason {
    None,
    RunUpdater,
    Restart,
    RestartWithTun,
    RestartWithDns,
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);

    ~MainWindow() override;

    qint64 GetCorePid();
    QString GetRunningConfigName();

    void prepare_exit();

    void refresh_proxy_list(const QList<int> &ids = {}, bool mayNeedReset = false,
                            RefreshAnchor anchor = RefreshAnchor::KeepPlace);

    void show_group(int gid);

    // Brings the tab of `gid` to the front, refreshing its list on the way.
    // Returns false when nothing was done - no such group, or it is already the
    // group on screen - so the caller knows it still owes the list a refresh.
    bool show_group_tab(int gid);

    void refresh_groups();

    void refresh_status(const QString &traffic_update = "");

    void update_traffic_graph(int proxyDl, int proxyUp, int directDl, int directUp);

    // `reason` names what asked for the start when it was not the user - a core
    // restart, a routing change, an auto selector - and goes into the log next
    // to the profile, so a restart nobody clicked can be told from one they did.
    void profile_start(int _id = -1, const QString &reason = {});

    void profile_stop(bool crash = false, bool block = false, bool manual = false);

    // ------------------------------------------------------- v2: hot swap (3.4)
    // Whether the running config was built out of `profileID` — the profile itself,
    // a hop of its chain, a member of its pool, a front/landing proxy or an outbound
    // of the routing profile. Editing any of those is worth applying, which is what
    // makes "I changed a hop of the running chain and it applied itself" work.
    bool running_build_uses(int profileID) const;

    // Whether starting `profileID` would need a full restart of the sing-box
    // instance rather than a slot retarget. Used by the dialogs to decide whether
    // to ask "restart proxy?" at all. Builds a config and throws it away, so call
    // it from user-driven paths only.
    bool swap_needs_full_restart(int profileID);

    // Compares the build of the running profile with a candidate and says whether
    // the candidate can replace it by retargeting slots. Every row of design table
    // 3.7 maps to one check in here.
    SwapPlan SwapEligibility(const std::shared_ptr<Configs::BuildConfigResult> &previous,
                             const std::shared_ptr<Configs::BuildConfigResult> &next) const;

    // Whether a swap-eligible candidate is the running build all over again -
    // the same outbounds, slots, Xray and domains once the generation suffix and
    // the fresh bridge ports are set aside. A settings dialog closed with OK, or a
    // profile saved unchanged, must not cost every connection through the proxy.
    bool build_unchanged(const std::shared_ptr<Configs::BuildConfigResult> &previous,
                         const std::shared_ptr<Configs::BuildConfigResult> &next) const;

    // Applies `result` to the running core: ReplaceRules (phase B) if the plan asks
    // for it, then SwapOutbounds. Runs off the UI thread and never restarts anything
    // itself - the caller acts on the outcome once it has let go of mu_starting.
    SwapOutcome profile_switch(const std::shared_ptr<Configs::Profile> &ent,
                               const std::shared_ptr<Configs::BuildConfigResult> &result,
                               const SwapPlan &plan, const QString &reason, bool interrupt);

    // One small request through the tunnel every half minute while a profile
    // runs; logs only when the answer changes from yes to no or back.
    void tunnel_probe_tick();

    int get_profile_to_start();

    void set_spmode_system_proxy(bool enable, bool save = true);

    void toggle_system_proxy();

    void set_spmode_vpn(bool enable, bool save = true);

    bool get_elevated_permissions(ExitReason reason = ExitReason::RestartWithTun);

    // Hands the profile table to a dialog that needs a profile picked: the dialog hides itself,
    // a banner above the table says what is being chosen (`prompt`), and `callback` gets the
    // profile id once the user double-clicks a row, presses Enter or uses the banner button.
    // Esc or the banner Cancel ends the mode too; `callback` then gets -1 so the dialog can
    // come back unchanged.
    void start_select_mode(QObject *context, const std::function<void(int)> &callback, const QString &prompt = {});

    void finish_select_mode(int id);

    void cancel_select_mode();

    // v2: chain editor — checks a chain that has not been saved yet, i.e. the hops
    // the dialog currently lists. Nothing is written to the profile tables; a
    // marker for the hop the auto-pick tried is stored by the dialog itself.
    // `done` fires on the UI thread, exactly once: ok, the latency, and why not.
    void chain_probe(const QList<int> &hopIDs,
                     const std::function<void(bool ok, int latencyMs, const QString &error)> &done);

    void RegisterHotkey(bool unregister);

    bool StopVPNProcess();

    void UpdateConnectionList(const QMap<QString, Stats::ConnectionMetadata>& toUpdate, const QMap<QString, Stats::ConnectionMetadata>& toAdd);

    void UpdateConnectionListWithRecreate(const QList<Stats::ConnectionMetadata>& connections);

    void UpdateDataView(bool force = false);

    void refresh_auto_selector_view();

    class DialogAutoSelector *m_autoSelectorDialog = nullptr;

    void setDownloadReport(const DownloadProgressReport& report, bool show);

signals:

    void profile_selected(int id);

public slots:

    void on_commitDataRequest();

    void on_menu_exit_triggered();

#ifndef MW_INTERFACE

private slots:

    void on_masterLogBrowser_customContextMenuRequested(const QPoint &pos);

    void on_menu_basic_settings_triggered();

    void on_menu_routing_settings_triggered();

    void on_menu_vpn_settings_triggered();

    void on_menu_hotkey_settings_triggered();

    void on_menu_add_from_input_triggered();

    void on_menu_add_from_clipboard_triggered();

    void on_menu_clone_triggered();

    void on_menu_move_triggered();

    void on_menu_delete_repeat_triggered();

    void on_menu_delete_triggered();

    void on_menu_reset_traffic_triggered();

    void on_menu_copy_links_triggered();

    void on_menu_copy_links_nkr_triggered();

    void on_menu_export_config_triggered();

    void display_qr_link(bool nkrFormat = false);

    void on_menu_scan_qr_triggered();

    void on_menu_clear_test_result_triggered();

    void on_menu_manage_groups_triggered();

    void on_menu_select_all_triggered();

    void on_menu_remove_unavailable_triggered();

    void on_menu_remove_invalid_triggered();

    void on_menu_remove_insecure_triggered();

    void on_menu_resolve_selected_triggered();

    void on_menu_resolve_domain_triggered();

    void on_menu_update_subscription_triggered();

    // PHANTOM. Implemented in src/ui/mainWindow/mainwindow_pipeline.cpp so the
    // additions stay in one file of our own rather than scattered through
    // upstream's.
    void on_menu_run_pipeline_triggered();

    void on_menu_set_reference_triggered();

    void on_menu_manage_identities_triggered();

    void on_menu_manage_checks_triggered();

    void on_menu_manage_plans_triggered();

    // v2: subscription blacklist. Implemented in
    // src/ui/mainWindow/mainwindow_blacklist.cpp.
    void on_menu_delete_blacklist_triggered();

    // Pool. Implemented in src/ui/mainWindow/mainwindow_pool.cpp.
    void on_menu_manage_sources_triggered();

    void on_menu_import_nekoray_triggered();

    // PHANTOM Mobile. Implemented in src/ui/mainWindow/mainwindow_import.cpp.
    void on_menu_export_mobile_triggered();

    // LAN sync (both directions, PC and phone on one network). Implemented in
    // src/ui/mainWindow/mainwindow_sync.cpp.
    void on_menu_lan_sync_triggered();

    // The bundle this machine hands to a syncing peer: the same one "Export to
    // phone" writes, with everything selected.
    [[nodiscard]] QJsonObject build_sync_bundle();

    // Merges a bundle a peer sent. Returns an empty string on success, a sentence
    // otherwise - the network layer reports it back to the other device verbatim.
    QString import_sync_bundle(const QJsonObject &bundle);

    void on_profilesTableView_doubleClicked(const QModelIndex &index);

    void on_profilesTableView_customContextMenuRequested(const QPoint &pos);

    void on_tabWidget_currentChanged(int index);

    void on_tabWidget_customContextMenuRequested(const QPoint& p);

private:
    Ui::MainWindow *ui;
    QElapsedTimer sinceWindowDeactivated;
    ProfilesTableModel *profilesTableModel = nullptr;

    ProfilesFilterProxyModel *profilesFilterModel = nullptr;
    QSystemTrayIcon *tray;
    QMenu *trayMenu = nullptr;    // tray context menu
    QPointer<TrayProfileSelector> traySelector;
    void openTraySelector(bool routing);
    QShortcut *shortcut_esc = new QShortcut(QKeySequence::Cancel, this);
    //
    QThreadPool *parallelCoreCallPool = new QThreadPool(this);
    std::unique_ptr<TestRunner> testRunner;
    // LAN sync. Created on first use and kept afterwards: a device on the network
    // must be able to start a sync with this machine without the dialog being open.
    std::unique_ptr<Sync::LanSyncService> lanSync;
    //
    Configs_sys::CoreProcess *core_process = nullptr;
    QMutex coreProcessMutex;
    QLocalServer *core_server = nullptr;
    bool rpc_started = false;
    qint64 vpn_pid = 0;
    //
    QTextDocument *qvLogDocument = new QTextDocument(this);
    //
    QString title_error;
    int icon_status = -1;
    std::shared_ptr<Configs::Profile> running;
    int last_running_profile_id = -1;
    // ------------------------------------------------------- v2: hot swap (3.4)
    // The build the running sing-box instance was given, kept so the next build can
    // be compared against it. Cleared by profile_stop.
    std::shared_ptr<Configs::BuildConfigResult> lastBuild_;
    // Xray -> sing-box bridge inbound ports of that build, fed into every later
    // build so the `inbounds` section comes out byte-identical.
    Configs::StableBuildState stableBuild_;
    // Generation of the running build. A fresh instance always starts at 1 (the
    // core infers that from Start), and every hot swap adds one.
    int config_generation_ = 1;
    // Set while a full restart owns the traffic hold, so the profile_stop inside
    // profile_start does not lift it again.
    bool guard_held_for_restart_ = false;
    // One-shot: forbids the next profile_start from swapping. Set when a hot switch
    // failed and the fix is to restart the instance after all.
    bool swap_forbidden_once_ = false;
    // This core answered ReplaceRules with an error once (phase B is not in it, or it
    // refused the rules), so a rules-only difference counts as a full restart rather
    // than costing a doomed round trip every time. Cleared by the next Start.
    bool replace_rules_unavailable_ = false;
    bool m_profileConnecting = false;
    bool m_profileDisconnecting = false;
    bool m_xrayGeoAssetBusy = false;
    std::atomic<bool> m_tunnelProbeBusy{false};
    int m_tunnelProbeFailures = 0;
    qint64 m_tunnelProbeFailSinceMs = 0;
    QString traffic_update_cache;
    qint64 last_test_time = 0;
    //
    int proxy_last_order = -1;
    bool select_mode = false;
    // Shown above the profile table only while select_mode is on.
    QWidget *select_banner = nullptr;
    QLabel *select_banner_label = nullptr;
    // On the status row and always visible; enabled exactly while a URL/IP
    // sweep, a pipeline run or a pool refresh is in flight.
    QPushButton *stop_testing_button = nullptr;
    QPushButton *pause_testing_button = nullptr;
    Configs::ScheduledTaskQueue scheduled_queue_;
    QMutex mu_starting;
    QMutex mu_stopping;
    QMutex mu_exit;
    ExitReason exit_reason = ExitReason::None;
    //
    QMutex mu_download_update;
    //
    QMutex connectionListMu;
    //
    int toolTipID;
    //
    SpeedWidget *speedChartWidget;
    //
    // for data view
    std::atomic<qint64> lastUpdatedMs = QDateTime::currentMSecsSinceEpoch();
    DataViewHtmlGenerator dataViewHtmlGenerator_;

    // shortcuts
    QList<QShortcut*> hiddenMenuShortcuts;

    // search
    ProfilesQuickFilterBar *m_quickFilterBar = nullptr;
    ProfilesFilterProxyModel::FilterState m_profileFilterState;

    QTimer *m_filterRefreshDebounce = nullptr;

    bool m_profilesTableHadFocus = false;
    int m_profilesScrollValue = 0;

    // log
    QStringList includeKeywords;
    QStringList excludeKeywords;
    QRegularExpression includeCombined;
    QRegularExpression excludeCombined;
    QMutex logMutex;
    QQueue<QString> logQueue;
    QWaitCondition logWaiter;
    Qv2ray::ui::SyntaxHighlighter *logHighlighter = nullptr;

    QMutex logPendingMutex;
    QString logPendingText;
    bool logFlushScheduled = false;

    struct LogFilter {
        bool enableInclude = false;
        bool enableExclude = false;
        QStringList includeKeywords;
        QStringList excludeKeywords;
        QRegularExpression includeCombined;
        QRegularExpression excludeCombined;
    };

    void append_log(const QString &log);

    void log_process_loop();

    // UI thread only.
    void flush_log_batch();

    bool should_print_log(const QString &log, const LogFilter &filter);

    void updateLogFilterFields();

    void setLogHighlighter(bool darkMode);

    void applyProfileFilters();
    void refreshQuickFilterBarMeta();

    QList<int> get_now_selected_list();
    void refresh_startstop_button();

    QList<int> get_selected_or_group();

    void set_system_proxy(bool enable);

    void saveProfileFocusState();

    void restoreProfileFocusState(RefreshAnchor anchor);

    void selectProfileRows(const QList<int> &rows);

    void focusProfilesTable(bool selectFirst);

    void clearUnavailableProfiles(bool confirm = true, QList<int> profileIDs = {});

    void dialog_message_impl(MwMessage cmd, const QStringList &args);

    void handle_deeplink_impl(const QString &url);

    void handle_addsub(const QString &url, const QString &name);

    void handle_import_route(const QString &url);

    void handle_add_remote_routes(const QString &url);

    void import_or_handle_deeplink(const QString &text);

    // PHANTOM. Runs the plan bound to `group` rather than to whatever group is
    // on screen, so the pool can be tested straight after a refresh without
    // making the user select it first.
    void run_pipeline_for(const std::shared_ptr<Configs::Group> &group);

    // Merges every enabled source into the pool, then optionally tests it.
    void refresh_pool();

    // Starts the plan on the first group whose re-check interval has elapsed.
    // One group per tick on purpose: a run holds the tester for its whole
    // length, so starting a second would only be refused.
    void check_group_rechecks();

    // Checks the server currently carrying traffic against the watchdog's
    // service check, on its own schedule. Cheap and non-blocking here: the
    // request itself happens on a worker.
    void service_watchdog_tick();

    // v2: per-subscription auto-update schedule. Refreshes the first
    // subscription whose own schedule has come due. One group per tick, and
    // never while anything else is moving profiles about. Implemented in
    // src/ui/mainWindow/mainwindow_schedule.cpp.
    void check_group_auto_updates();
    void check_pool_auto_updates();
    void drain_scheduled_queue();
    void resume_interrupted_tests();

    // v2: subscription blacklist. Bans the given profiles in the group that owns
    // them, if that group is a subscription. Returns how many rows were added;
    // 0 with no complaint when the group has no URL.
    int blacklist_profiles(const std::shared_ptr<Configs::Group> &group, const QList<int> &profileIDs,
                           const QString &reason, const QString &source);

    // Opens the blacklist window for one subscription.
    void show_group_blacklist(const std::shared_ptr<Configs::Group> &group);

    // True while a pipeline run / a pool refresh is in flight. Both are long, both move
    // profiles between groups, and "Stop Testing" has to offer itself for them too - a run
    // over a pool takes long enough that not being able to call it off is a defect.
    static bool pipeline_is_running();
    static bool pool_is_running();

    static bool pipeline_is_paused();
    static bool pool_is_paused();

    // Not static: stopping a pipeline means calling stop() on this window's
    // testRunner. The pool variant below only touches its static flags.
    bool pipeline_request_stop();
    static bool pool_request_stop();

    bool pipeline_request_pause();
    bool pipeline_request_resume();
    static bool pool_request_pause();
    static bool pool_request_resume();

    void refresh_proxy_list_column_size();

    void refresh_proxy_list_impl(const QList<int> &ids = {}, bool mayNeedReset = false);

    void refresh_proxy_list_impl_refresh_data(const QList<int>& ids = {}, bool mayNeedReset = false);

    void parseQrImage(const QPixmap *image);

    void importFromFiles(const QStringList &paths);

    void trayClickEvent();

    void keyPressEvent(QKeyEvent *event) override;

    void closeEvent(QCloseEvent *event) override;

    void changeEvent(QEvent *event) override;

    void showEvent(QShowEvent *event) override;

    void hideEvent(QHideEvent *event) override;

    void resizeEvent(QResizeEvent *event) override;

    void syncConnectionViewState();

    void dragEnterEvent(QDragEnterEvent *event);

    void dropEvent(QDropEvent* event) override;

    void applyLogBrowserFont();

    void applyTopBarMetrics();

    // Keeps the filter button in the tab bar's corner from being taller than
    // the bar, which would paint it over the table below.
    void syncTabCornerButton();
    QToolButton *tabCornerFilter = nullptr;

    QSize designMinimumSize;

    QTimer *m_proxyListRefreshDebounce = nullptr;
    void scheduleProxyListRefresh();

    bool m_adjustingColumns = false;

    //

    void HotkeyEvent(const QString &key);

    void RegisterHiddenMenuShortcuts(bool unregister = false);
    void registerMenuShortcuts(QMenu *menu, QSet<QKeySequence> &claimed);
    void collectMenuShortcuts(QMenu *menu, QSet<QKeySequence> &out);

    void setActionsData();

    QList<QAction*> getActionsForShortcut();

    void loadShortcuts();

    // rpc

    void setup_rpc(QLocalSocket *socket);

    bool verify_core_pid(QLocalSocket *socket);

    void rank_auto_selector(const std::shared_ptr<Configs::Profile>& ent, const QList<int>& stale = {});

    void on_auto_selector_exhausted(int profileID);

    void on_subscription_group_changed(int gid, const QList<int>& disturbed);

    bool auto_selector_ranked = false;

    bool handleXrayGeoAssetError(const QString& error, const QString& contextName);

    void url_test_current();

    bool set_system_dns(bool set, bool save_set = true);

    void CheckUpdate();

    void setupConnectionList();

    void setupConnectionSortMenu();

    friend class TestRunner;

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;

#endif // MW_INTERFACE
};

inline MainWindow *GetMainWindow() {
    return (MainWindow *) mainwindow;
}

void UI_InitMainWindow();

#ifdef Q_OS_LINUX
/*
 * Proxy class for interface org.freedesktop.portal.Request
 */
class OrgFreedesktopPortalRequestInterface : public QDBusAbstractInterface
{
    Q_OBJECT
public:
    OrgFreedesktopPortalRequestInterface(const QString& service,
                                         const QString& path,
                                         const QDBusConnection& connection,
                                         QObject* parent = nullptr);

    ~OrgFreedesktopPortalRequestInterface();

public Q_SLOTS:
    inline QDBusPendingReply<> Close()
    {
        QList<QVariant> argumentList;
        return asyncCallWithArgumentList(QStringLiteral("Close"), argumentList);
    }

Q_SIGNALS: // SIGNALS
    void Response(uint response, QVariantMap results);
};

namespace org {
namespace freedesktop {
namespace portal {
typedef ::OrgFreedesktopPortalRequestInterface Request;
}
}
}
#endif
