#pragma once

#include <QHash>
#include <QList>
#include <QMap>
#include <QMutex>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QWaitCondition>

#include <atomic>
#include <functional>
#include <memory>

#ifndef Q_MOC_RUN
#include <core/server/gen/libcore.pb.h>
#endif

#include "include/database/entities/Profile.h"

class MainWindow;

// Owns profile measuring: URL latency, egress IP and speed. Not a QObject: queued
// signals would reorder the synchronous progress path, and tr() would change context.
class TestRunner {
public:
    explicit TestRunner(MainWindow* mw) : mw_(mw) {}

    TestRunner(const TestRunner&) = delete;
    TestRunner& operator=(const TestRunner&) = delete;

    // v2: what one speed sweep is to measure, for callers that cannot use the
    // global settings - a pipeline stage carries its own thresholds, and the
    // mode and timeout have to match them.
    struct SpeedTestOptions {
        int mode = -1;      // Configs::TestConfig::{FULL, DL, UL, SIMPLEDL}; -1 = the global setting
        int timeoutMs = 0;  // 0 = the global setting
        QString simpleUrl;  // empty = the global setting
        // Measure the live connection instead of a list of profiles. Not something
        // a pipeline stage ever sets; it is here so the legacy two-argument
        // runSpeedTests can be a wrapper over this one rather than a second copy
        // of the same sweep.
        bool testCurrent = false;
        int checkpointGroupId = -1;
        bool resumeCheckpoint = false;
    };

    // `onFinished` fires on every exit path, so a caller may block on it.
    //
    // v2: `onResult` fires once a profile's result has been written back, so a
    // caller can act on verdicts as they land rather than only at the end. At most
    // once per profile per sweep: the poller drains partial results that the final
    // pass then re-applies, and one filter shared by both is what collapses the
    // two into one call. It fires on whichever thread applied the result - a poller
    // thread or a probe worker - so a consumer still has to be thread-safe.
    void runUrlTests(const QList<int>& profileIDs, const std::function<void()>& onFinished = {},
                     const std::function<void(int profileID)>& onResult = {},
                     int checkpointGroupId = -1, bool resumeCheckpoint = false);

    void runIpTests(const QList<int>& profileIDs);

    // The legacy form, kept as a wrapper: everything outside the pipeline wants
    // the global settings and has nothing to do when the sweep ends.
    void runSpeedTests(const QList<int>& profileIDs, bool testCurrent = false);

    // v2: same sweep, told what to measure and reporting back.
    void runSpeedTests(const QList<int>& profileIDs, const SpeedTestOptions& opts,
                       const std::function<void()>& onFinished,
                       const std::function<void(int profileID)>& onResult = {});

    // v2: chain editor — what probing a chain that is not saved produced.
    struct ChainProbeResult {
        bool ran = false;    // the probe reached the core and came back with a verdict
        int latencyMs = 0;   // > 0 when the chain answered
        QString error;       // why it did not, in words meant for the dialog
    };

    // Probes one hop list as the chain editor holds it, without saving a profile:
    // the hops are real profiles, the chain is synthetic. The probe is serialised
    // against the ordinary sweeps (one core instance, one test RPC at a time), and
    // `done` fires exactly once, on the UI thread, whatever happens.
    void runChainProbe(const QList<int>& hopIDs, const std::function<void(const ChainProbeResult&)>& done);

    bool isChainProbeRunning() const { return chainProbeRunning_.load(); }

    void stop();

    bool requestPause();

    bool requestResume();

    bool isPaused() const { return pauseRequested_.load(); }

    bool isRunning();

    // A profile stop has to cancel the test before tearing the instance down.
    bool isTestingCurrent() const { return testingCurrent_.load(); }

private:
    enum class LatencyKind { Url, Ip };

    struct Target {
        QString coreConfig;
        QString xrayConfig;
        QStringList xrayFullConfigs;
        QStringList outboundTags;
        QMap<QString, int> tag2entID;
        int entID = -1;
        // Not derivable from an empty outboundTags: a test-current run leaves
        // both empty but must let the core pick "proxy" over the config default.
        bool useDefaultOutbound = false;
        bool testCurrent = false;
    };

    void runLatencyGroup(LatencyKind kind, const QList<int>& requestedIDs,
                         const std::function<void()>& onFinished,
                         const std::function<void(int profileID)>& onResult = {},
                         int checkpointGroupId = -1, bool resumeCheckpoint = false);

    void waitIfPaused();

    void runUrlProbe(const Target& target, const std::function<void(int profileID)>& onResult);

    void runIpProbe(const Target& target);

    void runSpeedProbe(const Target& target, const SpeedTestOptions& opts,
                       const std::function<void(int profileID)>& onResult);

    // One URL probe of one built config, nothing written to the database. Used by
    // the chain editor's check, whose subject is not a stored profile.
    bool probeTargetOnce(const Target& target, int* latencyMs, QString* error);

    // Shared by the live progress poll and the final pass, which must not drift.
    void applyUrlResult(const std::shared_ptr<Configs::Profile>& ent, const libcore::URLTestResp& res);

    void applyIpResult(const std::shared_ptr<Configs::Profile>& ent, const libcore::IPTestRes& res);

    QString contextName(int entID) const;

    void pollSpeedTest(const QMap<QString, int>& tag2entID, bool testCurrent);

    void pollCountryTest(const QMap<QString, int>& tag2entID, bool testCurrent);

    void creditTraffic(const std::shared_ptr<Configs::Profile>& profile, const QString& tag,
                       qint64 curUp, qint64 curDown);

    MainWindow* mw_;

    // Held for a whole sweep, so it must never double as a per-batch latch.
    QMutex session_;
    // A poll thread is not joined, so a late tick must not drain the next sweep.
    std::atomic<quint64> sessionGen_ = 0;
    std::atomic<bool> stopRequested_ = false;
    std::atomic<bool> pauseRequested_ = false;
    QMutex pauseMu_;
    QWaitCondition pauseCond_;
    std::atomic<bool> testingCurrent_ = false;
    // The dialog's busy latch, separate from session_: session_ says "the core is
    // busy", this says "a chain probe is what is using it".
    std::atomic<bool> chainProbeRunning_ = false;

    // Tests dial the outbound directly and bypass the clash tracker, so their
    // bytes are counted only here, diffed per tag against the last report.
    QMutex creditMu_;
    QHash<QString, QPair<qint64, qint64>> credited_;
};
