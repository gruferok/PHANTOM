#pragma once

#include <QObject>
#include <QProcess>
#include <QStringList>

#include <memory>

namespace Configs {
    class RouteProfile;
}

namespace Configs_zapret {
    // One DPI-bypass strategy: the winws arguments applied to TCP and to QUIC. Kept as plain
    // argument strings because that is the vocabulary of zapret's own documentation — a user who
    // read it must be able to recognise, and paste, what is here.
    struct StrategyPreset {
        QString id;       // stable, stored in settings
        QString label;    // shown in the picker
        QString note;     // what kind of DPI it answers
        QString tcpArgs;  // arguments after the TCP filter
        QString udpArgs;  // arguments after the QUIC filter, empty when the preset leaves QUIC alone
    };

    // Zapret does not route traffic. It attaches to the WinDivert driver, catches outgoing
    // packets of the listed hosts and deforms them so that a DPI box fails to reassemble the
    // host name. The connection stays direct.
    //
    // Everything here runs on the UI thread except DownloadBinaries() and ProbeStrategies(),
    // which block and must be called from a worker.
    class ZapretManager : public QObject {
        Q_OBJECT

    public:
        static ZapretManager* Instance();

        // --- paths (all under <config>/zapret) ---
        static QString Dir();
        static QString BinDir();
        static QString WinwsPath();
        static QString UserListPath();
        static QString RuleListPath();
        static QString AutoListPath();
        static QString RemoteListPath(const QString& url);

        [[nodiscard]] static bool BinariesPresent();

        // Fetch winws + WinDivert from the pinned bundle revision, verifying every file against
        // the size and hash recorded in the source. Blocking. Returns an empty string on success.
        QString DownloadBinaries(const std::function<void(const QString&)>& progress = {});

        // Rewrite hosts-rules.txt from the rules that target the zapret outbound, so that a rule
        // saying "this domain goes through zapret" needs no second entry in a list.
        // Returns how many host entries were written.
        static int WriteRuleHosts(const std::shared_ptr<Configs::RouteProfile>& profile);

        // Full winws argument vector for the current settings. Fills *error and returns an empty
        // list when the configuration cannot produce a working run (no lists, no binaries...).
        [[nodiscard]] QStringList BuildArguments(QString* error) const;

        // Same, with the strategy and the host lists named explicitly. Used by the strategy
        // probe, which must try one preset against one host without touching the user's setup.
        [[nodiscard]] QStringList BuildArgumentsWith(const QString& presetId, const QStringList& listFiles,
                                                     bool autoList, QString* error) const;

        // One direct TLS handshake with `host`, bypassing every proxy. This is what a DPI box
        // interferes with, so it is also the honest way to ask whether a strategy works: an HTTP
        // request could quietly travel through the tunnel and report success that isn't there.
        [[nodiscard]] static bool ProbeHost(const QString& host, int timeoutMs = 5000);

        struct ProbeResult {
            QString presetId;
            QString label;
            int successes = 0;
            int attempts = 0;
        };

        // Try every preset against `host` and report how each did, best-effort in listed order.
        // Blocking, meant for a worker thread; `progress` is called with human-readable steps.
        // Stops early on the first preset that passes every attempt.
        //
        // The caller must stop a running instance first and restart it afterwards: only one
        // WinDivert filter may be attached at a time, and the process lives on the UI thread.
        QList<ProbeResult> ProbeStrategies(const QString& host, int attempts,
                                           const std::function<void(const QString&)>& progress);

        // Ask winws itself whether the arguments are valid (--dry-run). Returns an empty string
        // when they are. Cheap, and it catches a mistyped strategy before the driver sees traffic.
        [[nodiscard]] QString Verify(const QStringList& arguments) const;

        bool Start(QString* error);
        void Stop();
        [[nodiscard]] bool IsRunning() const;
        [[nodiscard]] qint64 ProcessId() const;

        // Start/stop according to the enabled flag; called when a profile starts and stops.
        void SyncWithSettings();

        // Stop winws for good, on the way out of the application. Nothing starts it again
        // afterwards: a teardown queues work of its own, and a helper that outlives the window
        // that can stop it keeps deforming packets with nobody left to say so.
        void Shutdown();

        [[nodiscard]] static const QList<StrategyPreset>& Presets();
        [[nodiscard]] static StrategyPreset PresetById(const QString& id);

        // Addresses excluded from the WinDivert filter: the servers of the running profile. Left
        // in the header because the Zapret tab shows them — a user must be able to see why their
        // tunnel is not being deformed.
        [[nodiscard]] static QStringList ExcludedAddresses();

    signals:
        void stateChanged();

    private:
        explicit ZapretManager(QObject* parent = nullptr);

        QProcess* process = nullptr;
        int consecutiveFailures = 0;
        qint64 lastStartMs = 0;
        bool shuttingDown = false;
        // What winws last said, kept because the interesting part is printed in the moment
        // between starting and dying, when nobody is reading the log yet.
        QStringList recentOutput;
        // The packet filter of the last run. When the driver refuses one, the text of it is the
        // entire diagnosis, and it is assembled from six settings that are nowhere on one screen.
        QString lastFilter;

        void wireProcess();

        // End a winws left behind by a previous run of this application. winws refuses to start
        // a second copy with the same filter, so a single orphan - from a crash, or from the
        // process being killed - makes zapret unstartable until someone finds it by hand.
        static void endStrayWinws();
    };
} // namespace Configs_zapret
