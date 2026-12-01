#pragma once

#include "Database.h"
#include "include/global/Const.hpp"
#include <QMutexLocker>
#include <QJsonObject>
#include <QMap>
#include <QKeySequence>
#include <atomic>

#ifdef Q_OS_WIN
#include "include/sys/windows/WinVersion.h"
#endif

namespace Configs {
    class SettingsRepo {
    private:
        Database& db;

        QMap<QString, bool*>        boolMap;
        QMap<QString, int*>         intMap;
        QMap<QString, QString*>     stringMap;
        QMap<QString, QStringList*> stringListMap;

        void initMaps();
        void createTables() const;
        void loadAllSettings();
        void saveAllSettings() const;

    public:
        // Applies values from a NekoRay/NekoBox settings object by key name.
        //
        // No translation table is needed: Throne inherited NekoRay's DataStore
        // key names wholesale, so `sub_clear`, `vpn_strict_route` and the rest
        // already line up. Only the maps know each key's type, and they are
        // private, which is why this lives here rather than in the importer.
        //
        // Returns how many settings actually changed. Keys PHANTOM no longer
        // has are collected into `unknownKeys` rather than dropped silently.
        int ImportLegacyKeys(const QJsonObject& source, QStringList* unknownKeys = nullptr);

        bool noSave = false;

        explicit SettingsRepo(Database& database);
        
        // Save all settings to database (like old Save() method)
        bool Save();
        
        // Public fields (mirroring DataStore interface for direct access)
        
        // Running (not saved to DB, runtime state only)
        QString core_socket_name = "";
        int started_id = NoProfileId;
        bool core_running = false;
        bool prepare_exit = false;
        bool spmode_vpn = false;
        bool spmode_system_proxy = false;
        QString appdataDir = "";
        QStringList ignoreConnTag = {};
        int imported_count = 0;
        bool refreshing_group_list = false;
        bool refreshing_group = false;
        std::atomic<int> resolve_count = 0;

        // Flags (not saved to DB, runtime flags only)
        QStringList argv = {};
        bool flag_use_appdata = false;
        bool flag_many = false;
        bool flag_tray = false;
        bool flag_debug = false;
        bool flag_restart_tun_on = false;
        bool flag_dns_set = false;
        
        // Saved settings (mirroring DataStore "Saved" section)
        
        // Misc
        QString mainWindowGeometry;
        QString log_level = "info";
        QString test_latency_url = "http://cp.cloudflare.com/";
        // LAN sync: the name this PC shows to the other device. Empty means "use
        // the machine's hostname", which is what most people want and what the
        // service falls back to.
        QString lan_sync_name = "";
        int url_test_timeout_ms = 3000;
        bool disable_tray = false;
        int test_concurrent = 10;
        bool disable_traffic_stats = false;
        int current_group = 0; // group id
        QString mux_protocol = "smux";
        bool mux_padding = false;
        int mux_concurrency = 8;
        bool mux_default_on = false;
        // TLS fragment: which implementation profiles use ("built-in" = sing-box
        // tls.fragment, "custom" = hiddify dialer-level tls_fragment), and whether
        // profiles left on "Keep Default" should be fragmented.
        QString fragment_implementation = "built-in";
        bool fragment_default_on = false;
        // Custom (hiddify) fragment parameters, each a "min-max" range: bytes per
        // ClientHello fragment, and milliseconds to sleep between bursts. Only the
        // custom implementation uses these.
        QString fragment_size = "10-100";
        QString fragment_sleep = "2-5";
        // TLS tricks (mixed-case SNI): default for profiles left on "Keep Default".
        bool tls_tricks_default_on = false;
        // The group the pool's sources are merged into; -1 until the first
        // refresh creates it. Held in settings rather than on a group because
        // there is exactly one pool, and a flag on every group would let two
        // claim the role.
        int pool_group_id = -1;
        // How long a rejected server stays out of the pool before a source may
        // bring it back. A server can fail a run because it was down for five
        // minutes, so the sentence has to end; it must not end on the very next
        // refresh either, or every run re-tests the whole graveyard.
        int pool_quarantine_hours = 24;
        // Run the pool's test plan as soon as a refresh finishes.
        bool pool_run_plan_after_update = false;
        // Pool auto-update schedule: daily at HH:mm or every N minutes (0 = off).
        int pool_auto_update_minutes = 0;
        QString pool_auto_update_at = "";
        qint64 pool_auto_update_last = 0;
        // v2: subscription blacklist. Whether "Remove unavailable" also bans what
        // it removes in the subscription it removed it from. Remembered from the
        // confirmation dialog's checkbox, off to begin with: removing a server
        // that was down for five minutes is undone by the next refresh, and
        // banning it is not.
        bool blacklist_on_remove_unavailable = false;
        // Which service check watches the server currently carrying traffic;
        // -1 is off. The auto-selector already re-probes its members, but its
        // probe is a URL test - it can only tell whether the server answers,
        // and a server that answers while the service it is wanted for refuses
        // the region looks perfectly healthy to it.
        int watchdog_check_id = -1;
        // Seconds between those checks. Deliberately slower than the selector's
        // own watch interval: this one leaves the machine over the tunnel and
        // asks a real service, so it costs a request each time.
        int watchdog_interval_sec = 120;
        // PHANTOM's own Chromium for session checks (BrowserSession). Empty path/profile
        // mean the defaults: the newest Playwright Chromium under %LOCALAPPDATA%ms-playwright
        // and %LOCALAPPDATA%PHANTOMstudio-browser.
        QString studio_browser_path = "";
        QString studio_browser_profile = "";
        int studio_browser_port = 9229;
        // How long a run waits for the user to sign in to Google before stopping.
        int studio_login_timeout_min = 10;
        // Adapter the core binds its outgoing connections to; empty means it
        // follows the default route, which is what it did before this existed.
        // On a machine with a second default route - a VPN client, a virtual
        // adapter - a momentary drop on the real link hands the route to that
        // one, the core follows it, and every connection through the tunnel is
        // closed and does not come back until the next network event.
        QString default_interface = "";
        QString theme = "0";
        // Set once, the first time this build sees a profile that upstream had
        // already migrated to "System". Without it the brand theme could only
        // reach brand-new profiles, and every existing one would keep the
        // inherited look forever; with it, the switch happens once and any
        // later choice of the user's sticks.
        bool theme_brand_applied = false;
        int language = 0;
        QString font = "";
        int font_size = 0;
        QString mw_size = "";
        bool log_enable_include = false;
        bool log_enable_exclude = false;
        QStringList log_include_keyword = {};
        QStringList log_include_regex = {};
        QStringList log_exclude_keyword = {};
        QStringList log_exclude_regex = {};
        bool log_auto_scroll = true;
        bool start_minimal = false;
        int max_log_line = 200;
        // On-disk diagnostic log only; log_level is the core's browser verbosity.
        QString log_file_level = "debug";
        QString splitter_state = "";
        bool enable_stats = true;
        int stats_tab = 0; // either connection or log
        // Traffic-statistics module: days of hour-resolution history to retain
        // (the 48h minute-resolution window is fixed). Clamped to >= 1 in use.
        int traffic_stats_retention_days = 90;
        bool disable_traffic_aggregation = false;
        int speed_test_mode = TestConfig::FULL;
        int speed_test_timeout_ms = 5000;
        QString simple_dl_url = "http://cachefly.cachefly.net/1mb.test";
        bool allow_beta_update = false;
        bool show_system_dns = false;
        bool use_custom_icons = false;
        bool skip_delete_confirmation = false;
        // Fold each config's security into the proxy table's Type column.
        bool show_config_security = false;
        // Proxy table column whose filter field was last used; -1 until one is.
        int last_filter_column = -1;

        // phantom:// URL scheme: mirror of what we last wrote to the OS (registry/desktop/bundle).
        // Re-registered on startup only when the current state differs (e.g. install moved).
        QString url_scheme_mirror = "";

        // Network
        bool net_use_proxy = false;
        bool net_insecure = false;
        bool reset_proxy_on_disable_sp = false;

        // Subscription
        QString user_agent = ""; // set at main.cpp
        // Auto-update interval in minutes; sign encodes the enable checkbox (negative =
        // disabled), magnitude is the interval (ignored if < 30). *_last is the epoch-seconds
        // of the last auto-update sweep, used to decide when the next one is due.
        int sub_auto_update = -30;
        qint64 sub_auto_update_last = 0;
        bool sub_clear = false;
        bool sub_show_change_popup = true;
        bool sub_send_hwid = false;
        QString sub_custom_hwid_params = "";
        bool allow_stopping_active_profile = false;

        // Security
        bool skip_cert = false;
        QString utlsFingerprint = "";
        bool disable_run_admin = false; // windows only
        bool use_mozilla_certs = false;

        // Remember. The whole session-restore chain hangs off remember_enable:
        // the profile that autostarts (mainwindow_setup), and the Tun / system
        // proxy modes brought back once the core is up (mainwindow_deeplink).
        // PHANTOM comes back up as it went down, so this is on by default -
        // Throne shipped it off, hence session_restore_migrated below.
        bool remember_system_proxy = false;
        bool remember_tun = false;
        int remember_id = NoProfileId;
        bool remember_enable = true;
        // One-shot marker: databases written before restore-by-default carry an
        // explicit remember_enable=false that is nobody's decision, only the old
        // default. Flipped once on load, so a later opt-out is left alone.
        bool session_restore_migrated = false;
        bool windows_set_admin = false;
        QMap<QString, QKeySequence> shortcuts;

        // Routing
        int current_route_id = 1;
        // Set once the user has explicitly chosen a route profile; a bundle that
        // names an `active` route may not silently re-route a device that already
        // chose one of its own.
        bool routeChosenByUser = false;
        // Remote routing-profile auto-update, same sign-encoded-interval scheme as
        // sub_auto_update (negative = disabled, magnitude = minutes). Default: daily.
        int route_auto_update = -1440;
        qint64 route_auto_update_last = 0;
        QString remote_dns = "https://8.8.8.8/dns-query";
        QString remote_dns_strategy = "";
        QString direct_dns = "localhost";
        QString direct_dns_strategy = "";
        int dns_cache_capacity = 65536;
        bool dns_disable_cache = false;
        bool dns_disable_expire = false;
        bool dns_reverse_mapping = false;
        bool enable_dns_routing = true;
        bool use_dns_object = false;
        QString dns_object = "";
        QString dns_final_out = "remote";
        QString resolve_domain_strategy = "";
        QString default_domain_strategy = "";
        int ruleset_mirror = Mirrors::CLOUDFLARE;

        // Socks & HTTP Inbound
        bool disable_mixed_inbound = false;
        QString inbound_address = "127.0.0.1";
        int inbound_socks_port = 2080; // Mixed, actually
        bool random_inbound_port = false;
        QString custom_inbound = "{\"inbounds\": []}";
        QString proxy_scheme = "{ip}:{port}";
        bool inbound_auth = false;
        QString inbound_user = "";
        QString inbound_pass = "";

        // Routing
        QString custom_route_global = "{\"rules\": []}";
        QString active_routing = "Default";
        bool adblock_enable = false;

        // VPN
        bool fake_dns = false;
        bool enable_tun_routing = false;
#ifdef Q_OS_MACOS
        QString vpn_implementation = "gvisor";
        bool vpn_strict_route = false;
#elif defined(Q_OS_WIN)
        QString vpn_implementation = WinVersion::IsBuildNumGreaterOrEqual(BuildNumber::Windows_10_1507) ? "system" : "gvisor";
        bool vpn_strict_route = WinVersion::IsBuildNumGreaterOrEqual(BuildNumber::Windows_10_1507);
#else
        QString vpn_implementation = "system";
        bool vpn_strict_route = false;
#endif
        // Linux only: emit `auto_redirect` on the Tun inbound. Newer kernels need it for the
        // system/mixed stacks to pass traffic, at the cost of this host acting as a gateway.
        bool vpn_auto_redirect = true;
        int vpn_mtu = 1500;
        bool disable_private_range_bypass = false;
        bool vpn_ipv6 = false;
        QString vpn_tun_ipv4_cidr = "172.19.0.1/24";
        QString vpn_tun_ipv6_cidr = "fdfe:dcba:9876::1/96";
        bool disable_privilege_req = false;

        // v2: hot swap (docs/superpowers/specs/2026-09-14-hot-swap-design.md, 3.4/3.5/3.2)
        // Retarget the slots of a running core instead of restarting it whenever the
        // sections outside `outbounds` are unchanged.
        //
        // Drop the connections that still ran through the replaced server the moment
        // the switch lands (the user's decision, 2026-09-14), which also lets the old
        // generation be removed at once.
        bool swap_interrupt_connections = true;
        // Only in effect while swap_interrupt_connections is off: how long the
        // replaced generation stays alive so its streams can finish.
        int swap_drain_seconds = 30;
        // Safety net for the WFP traffic hold: it lifts itself after this many
        // seconds, so a restart that never finishes cannot strand the machine.
        int guard_hold_timeout_sec = 60;
        // Ask "restart proxy?" only when the change really needs a full restart; a
        // hot swap is applied without asking.
        bool ask_before_full_restart = true;
        // "always" (default) upgrades a UDP/QUIC remote DNS to DoH whatever the
        // profile is, which keeps the dns section independent of it. "when_xray"
        // keeps the old behaviour, at the price of a full restart whenever a switch
        // crosses between a sing-box and an Xray profile.
        QString dns_remote_upgrade_for_xray = "always";

        // NTP
        bool enable_ntp = false;
        QString ntp_server_address = "";
        int ntp_server_port = 0;
        QString ntp_interval = "";
        QString ntp_outbound = "direct"; // "direct" or "proxy"

        // Warp
        bool enable_warp = false;
        QString warp_private_key = "";
        QString warp_public_key = "";
        QStringList warp_ifc_addrs = {};
        QString warp_ep = "";
        QStringList warp_reserved = {};

        // Zapret (DPI deformation on the way out; see docs/superpowers/specs/2026-08-17-zapret-design.md).
        // The host lists themselves are files under <config>/zapret, because winws reads them
        // from disk; only their sources and the run parameters live here.
        bool zapret_enable = false;
        bool zapret_autolist = false;          // let winws keep its own list of failing hosts
        QString zapret_strategy_id = "fake_split2";
        QString zapret_strategy_note = "";     // how that strategy was arrived at, shown to the user
        QString zapret_ports_tcp = "80,443";
        QString zapret_ports_udp = "443";
        QString zapret_bin_commit = "";        // bundle revision the downloaded binaries came from
        QStringList zapret_lists = {};         // URLs of enabled external host lists

        // Hijack
        bool enable_dns_server = false;
        bool dns_server_listen_lan = false;
        int dns_server_listen_port = 53;
        QString dns_v4_resp = "127.0.0.1";
        QString dns_v6_resp = "::1";
        QStringList dns_server_rules = {};
        bool enable_redirect = false;
        QString redirect_listen_address = "127.0.0.1";
        int redirect_listen_port = 443;

        // System dns
        bool system_dns_set = false;

        // Hotkey
        QString hotkey_mainwindow = "";
        QString hotkey_group = "";
        QString hotkey_route = "";
        QString hotkey_system_proxy_menu = "";
        QString hotkey_toggle_system_proxy = "";

        // Core
        int core_box_clash_api = -9090;
        QString core_box_clash_listen_addr = "127.0.0.1";
        QString core_box_clash_api_secret = "";
        QString core_box_underlying_dns = "";
        int core_dns_in_port = 5533;

        // Xray
        QString xray_log_level = "warning";
        int xray_mux_concurrency = 8;
        bool xray_mux_default_on = false;
        // VLESS that sing-box can build is built by sing-box. One core in a chain is
        // worth more than one core per link: every sing-box <-> Xray boundary in a
        // chain is a socks bridge, and a chain may only cross twice
        // (generate.cpp, chainScanError). Importing reality/vision as Xray by default
        // is what made hysteria2 + vless chains bounce between cores and fail.
        Xray::XrayVlessPreference xray_vless_preference = Xray::XhttpOnly;
        // Download URLs for the Xray routing data files (geoip.dat / geosite.dat).
        // Needed when a full Xray config's routing references geoip:/geosite: tags.
        // Fetched on demand into GetBasePath(), which the core exposes to Xray via
        // the XRAY_LOCATION_ASSET env var.
        QString xray_geoip_url = "https://github.com/Loyalsoldier/v2ray-rules-dat/raw/release/geoip.dat";
        QString xray_geosite_url = "https://github.com/Loyalsoldier/v2ray-rules-dat/raw/release/geosite.dat";

        // Extra Core Paths
        QStringList extraCorePaths = {};

        // Bind address/interface custom entry history (last 5 per field)
        QStringList dial_bind_interface_history = {};
        QStringList dial_inet4_bind_address_history = {};
        QStringList dial_inet6_bind_address_history = {};

        // Methods
        void UpdateStartedId(int id);

        [[nodiscard]] QString GetUserAgent(bool isDefault = false) const;
        
        // Extra Core Paths methods
        [[nodiscard]] QStringList GetExtraCorePaths() const;
        bool AddExtraCorePath(const QString &path);
    };
}
