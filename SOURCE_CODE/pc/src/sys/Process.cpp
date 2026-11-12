#include "include/sys/Process.hpp"
#include "include/global/Configs.hpp"
#include "include/global/Logger.hpp"
#include "include/sys/NetGuard.h"

#include <QTimer>
#include <QDir>
#include <QApplication>



#include "include/ui/mainwindow.h"

namespace Configs_sys {
    CoreProcess::~CoreProcess() {
    }

    void CoreProcess::Kill() {
        // Read by the finished handler's crash classifier: what follows is this
        // side ending the process on purpose, not the process dying.
        m_killedByUs = true;
        kill();
        waitForFinished();
    }

    CoreProcess::CoreProcess(const QString &core_path, const QString &socketName, bool debugMode)
        : m_socketName(socketName), m_debugMode(debugMode) {
        program = core_path;

        connect(this, &QProcess::readyReadStandardOutput, this, [&]() {
            auto log = readAllStandardOutput();
            if (log.contains("Extra process exited unexpectedly"))
            {
                MW_show_log("Extra Core exited, stopping profile...");
                MW_dialog_message(MwMessage::CoreCrashed, {});
            }
            if (logCounter.fetchAndAddRelaxed(log.count("\n")) > Configs::dataManager->settingsRepo->max_log_line) {
                // Over the per-second budget: the per-connection lines can go, but a
                // panic or an exit notice arriving in the same burst must not.
                QString kept;
                for (const auto &line : QString::fromUtf8(log).split('\n')) {
                    if (!Logging::IsCoreEventLine(line)) continue;
                    kept += line;
                    kept += '\n';
                }
                if (!kept.isEmpty()) MW_show_log(kept);
                return;
            }
            MW_show_log(log);
        });
        connect(this, &QProcess::readyReadStandardError, this, [&]() {
            auto log = readAllStandardError().trimmed();
            MW_show_log(log);
        });
        connect(this, &QProcess::errorOccurred, this, [&](ProcessError error) {
            if (error == FailedToStart) {
                failed_to_start = true;
                MW_show_log("start core error occurred: " + errorString() + "\n");
            }
            LOG_ERROR(QString("core process error %1: %2").arg(static_cast<int>(error)).arg(errorString()));
        });
        connect(this, &QProcess::finished, this, [&](int exitCode, ExitStatus exitStatus) {
            // A3-10 (agent 3, wave 0): a process this side ended on purpose is
            // not a crash, whatever exit code or status the platform's
            // termination call leaves behind (TerminateProcess gives a nonzero
            // code, a signal gives CrashExit — both used to log Error "crash"
            // lines for every ordinary stop and restart). Anything else with a
            // nonzero code still gets the Error level it always had.
            const bool stoppedByRequest = m_killedByUs;
            m_killedByUs = false;
            const bool crashed = !stoppedByRequest && (exitStatus == CrashExit || exitCode != 0);
            Logging::Write(crashed ? Logging::Level::Error : Logging::Level::Info,
                           QString("core process exited: code=%1 status=%2%3%4")
                                .arg(exitCode)
                                .arg(exitStatus == CrashExit ? "crash" : "normal")
                                .arg(stoppedByRequest ? " (stopped by request)" : "")
                                .arg(Configs::dataManager->settingsRepo->prepare_exit ? " (during shutdown)" : ""));
        });
        connect(this, &QProcess::stateChanged, this, [&](ProcessState state) {
            if (state == NotRunning) {
                Configs::dataManager->settingsRepo->core_running = false;
                qDebug() << "Core stated changed to not running";
            }

            if (!Configs::dataManager->settingsRepo->prepare_exit && state == NotRunning) {
                if (failed_to_start) return; // no retry
                if (restarting) return;

                // v2: hot swap (design 3.5) — the core is gone and so are the Tun
                // adapter, its routes and sing-tun's own WFP filters: from this
                // instant everything on the machine would leave directly. Hold the
                // traffic first, before the cleanup and the restart.
                //
                // Only when a profile restart is actually coming: started_id is
                // what start_profile_when_core_is_up is taken from below, and with
                // no profile to restart nothing would ever release the hold - the
                // tray's "Restart Proxy" (stop, then Kill), a core exit with Tun
                // merely ticked, or a "Reset" after a failed Start would all leave
                // the machine offline until the safety timer.
                // v3 (V2-301): a guard that could not engage must never be
                // followed by a silent restart - that gap is the only reason the
                // guard exists. Record the outcome now, act on it after the
                // cleanup, so `profile_stop` still runs either way.
                const bool guard_held = Configs::dataManager->settingsRepo->started_id < 0
                                        || NetGuard::Hold("core exited");

                MW_show_log("[Fatal] " + QObject::tr("Core exited, cleaning up..."));

                GetMainWindow()->profile_stop(true, true);

                // v4 (V2-301): the refusal is checked before the rate limit, not
                // after it. Both conditions mean "the core came back too fast", and
                // the rate limit used to win the race and log "core exits too
                // frequently" - a message about frequency - while the real news was
                // that WFP refused to block direct egress and traffic is not
                // tunnelled. A security message must not be masked by a routine one,
                // and this is the only path where it could be.
                //
                // Observable side effect, named so the next reader does not take it
                // for an oversight: because the refusal now returns before the rate
                // limit, `coreRestartTimer` is no longer reset by it. That is the
                // accurate behaviour - the frequency of crashes is a property of the
                // core, not of whether the guard engaged - but it is a change.
                if (!guard_held) {
                    MW_show_log("[ERROR] " + QObject::tr("Traffic guard could not block direct egress; "
                                                         "automatic restart refused. Traffic is NOT tunnelled."));
                    start_profile_when_core_is_up = -1;
                    return;
                }

                // Retry rate limit
                if (coreRestartTimer.isValid()) {
                    if (coreRestartTimer.restart() < 10 * 1000) {
                        coreRestartTimer = QElapsedTimer();
                        MW_show_log("[ERROR] " + QObject::tr("Core exits too frequently, stop automatic restart this profile."));
                        // v2: no restart is coming, so nothing will ever release the
                        // hold - lift it now rather than leave the machine offline
                        // until the safety timer fires (design 3.5).
                        NetGuard::Release("core exits too frequently");
                        start_profile_when_core_is_up = -1;
                        return;
                    }
                } else {
                    coreRestartTimer.start();
                }

                // Restart
                start_profile_when_core_is_up = Configs::dataManager->settingsRepo->started_id;
                MW_show_log("[Warn] " + QObject::tr("Restarting the core ..."));
                setTimeout([=,this] { Restart(); }, this, 200);
            }
        });
    }

    void CoreProcess::Start() {
        if (started) return;
        started = true;
        // A3-10: a Kill() that never reached a running process leaves the flag
        // set with no finished signal to consume it; the next run must start
        // from a clean slate or its first exit would read as "stopped by
        // request".
        m_killedByUs = false;

        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("THRONE_CORE_SOCKET", m_socketName);
        // Turns an unrecovered Go panic into a real abort, so it dumps all
        // goroutine stacks and WER captures a minidump of the core too.
        env.insert("GOTRACEBACK", "crash");
        if (m_debugMode) env.insert("THRONE_CORE_DEBUG", "1");
        // Point Xray-core's asset loader at our writable config dir so full Xray
        // configs whose routing uses geoip:/geosite: tags can find geoip.dat /
        // geosite.dat there. Setting it here (rather than in the Go core) means a
        // later on-demand download lands in this same dir and is picked up on the
        // next profile start with no core restart.
        env.insert("XRAY_LOCATION_ASSET", Configs::GetBasePath());
        setProcessEnvironment(env);
        start(program, {});
    }

    void CoreProcess::Restart() {
        restarting = true;
        kill();
        // V2-108 (agent 3, wave 1): wait for the fact of exit, not a 500ms hope.
        // If the old core is still alive, Start() silently refuses to launch a
        // new one (Qt rejects start() on an already-running QProcess) while
        // `started` claims a core is coming up — and the eventual exit then
        // runs the full crash path on top of the lie. Bounded so a wedged
        // process cannot freeze the UI thread forever either.
        if (!waitForFinished(3000) && state() != QProcess::NotRunning) {
            // Still alive after a hard kill and 3 s: do not fake a restart.
            // Let the crash path (traffic hold + honest cleanup + its own
            // retry) handle the exit whenever it actually happens.
            restarting = false;
            started = false;
            return;
        }
        started = false;
        Start();
        restarting = false;
    }

} // namespace Configs_sys
