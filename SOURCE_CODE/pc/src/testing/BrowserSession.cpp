#include "include/testing/BrowserSession.h"

#include "include/api/RPC.h"
#include "include/database/SettingsRepo.h"
#include "include/global/Configs.hpp"
#include "include/global/Utils.hpp"
#include "include/testing/BrowserSessionCore.h"

#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QThread>

#include <atomic>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#pragma comment(lib, "iphlpapi.lib")
#endif

#include <QMutex>
#include <QHash>

namespace Configs {
    namespace {
        const QString kLoginUrl = QStringLiteral("https://aistudio.google.com");

        QString localAppData() {
            const QString env = qEnvironmentVariable("LOCALAPPDATA");
            if (!env.isEmpty()) return env;
            return QDir::home().filePath(QStringLiteral("AppData/Local"));
        }

        QString browserPath() {
            const QString stored = dataManager->settingsRepo->studio_browser_path.trimmed();
            return stored.isEmpty() ? BrowserSession::DefaultBrowserPath() : stored;
        }

        QString profileDir() {
            const QString stored = dataManager->settingsRepo->studio_browser_profile.trimmed();
            return stored.isEmpty() ? BrowserSession::DefaultProfileDir() : stored;
        }

        int port() {
            const int stored = dataManager->settingsRepo->studio_browser_port;
            return stored > 0 && stored < 65536 ? stored : 9229;
        }

        void logLine(const QString& line) {
            if (MW_show_log) MW_show_log(QStringLiteral("[browser] ") + line);
        }

        // The DevTools port answers as a browser: /json/version names a
        // webSocketDebuggerUrl. A bare TCP connect is not enough - 9229 is also
        // Node's inspector port.
        bool cdpAlive() {
            QTcpSocket socket;
            socket.setProxy(QNetworkProxy::NoProxy);
            socket.connectToHost(QHostAddress(QHostAddress::LocalHost), static_cast<quint16>(port()));
            if (!socket.waitForConnected(700)) return false;
            socket.write("GET /json/version HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
            if (!socket.waitForBytesWritten(700)) return false;
            QByteArray reply;
            while (reply.size() < 65536 && socket.waitForReadyRead(1000)) {
                reply += socket.readAll();
                if (reply.contains("webSocketDebuggerUrl")) return true;
            }
            return reply.contains("webSocketDebuggerUrl");
        }

        QString launch(const bool visible) {
            const QString path = browserPath();
            if (!QFileInfo::exists(path)) {
                return QObject::tr("The PHANTOM browser was not found at \"%1\" - set its path in Service checks")
                    .arg(QDir::toNativeSeparators(path));
            }
            const QString profile = profileDir();
            QDir().mkpath(profile);
            QStringList args = {
                QStringLiteral("--user-data-dir=%1").arg(QDir::toNativeSeparators(profile)),
                QStringLiteral("--remote-debugging-port=%1").arg(port()),
                QStringLiteral("--remote-debugging-address=127.0.0.1"),
                QStringLiteral("--no-first-run"),
                QStringLiteral("--no-default-browser-check"),
            };
            // AI Studio in both cases: a Google page left open is what keeps
            // Google rotating the session cookies instead of letting them lapse.
            args << kLoginUrl;

            QProcess process;
            process.setProgram(path);
            process.setArguments(args);
#ifdef Q_OS_WIN
            if (!visible) {
                // Shown minimized and not activated, so it never takes the focus
                // from whatever the user is doing. Minimized again over DevTools
                // once the port is up (Chromium may restore its saved placement).
                process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* cpa) {
                    cpa->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
                    cpa->startupInfo->wShowWindow = SW_SHOWMINNOACTIVE;
                });
            }
#endif
            qint64 pid = 0;
            if (!process.startDetached(&pid)) {
                return QObject::tr("Could not start the PHANTOM browser \"%1\"").arg(QDir::toNativeSeparators(path));
            }
            logLine(visible ? QObject::tr("Opened the browser for a Google login (port %1).").arg(port())
                            : QObject::tr("Started the browser minimized (port %1).").arg(port()));
            return {};
        }

        bool closeBrowser() {
            if (API::defaultClient == nullptr) return false;
            bool rpcOK = false;
            const auto resp = API::defaultClient->BrowserCookies(&rpcOK, port(), {}, true);
            return rpcOK && resp.error.value().empty();
        }

        void minimizeBrowser() {
            if (API::defaultClient == nullptr) return;
            bool rpcOK = false;
            (void) API::defaultClient->BrowserCookies(&rpcOK, port(), {}, false, true);
        }

        // PowerShell that is true for a process whose command line carries
        // --user-data-dir=<PHANTOM profile> (quoted or not, and not a longer path
        // that merely starts with it). The only test by which a process counts as
        // PHANTOM's browser.
        QString profileMatchExpression() {
            QString profile = QDir::toNativeSeparators(profileDir());
            profile.replace(QLatin1Char('\''), QStringLiteral("''"));
            return QStringLiteral("($_.CommandLine -and ($_.CommandLine -match ('--user-data-dir=\"?' + "
                                  "[regex]::Escape('%1') + '\"?(\\s|$)')))")
                .arg(profile);
        }

        QString runPowerShell(const QString& script) {
            QProcess process;
            process.start(QStringLiteral("powershell"), {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                                                         QStringLiteral("-Command"), script});
            if (!process.waitForFinished(20000)) {
                process.kill();
                return {};
            }
            return QString::fromLocal8Bit(process.readAllStandardOutput()).trimmed();
        }

        // Last resort for an instance that ignored Browser.close: browser
        // processes running on PHANTOM's profile, and nothing else. No process
        // trees, no pids remembered from earlier (a pid may have been reused).
        void killBrowser() {
            runPowerShell(QStringLiteral("Get-CimInstance Win32_Process | Where-Object { %1 -and -not "
                                         "$_.CommandLine.Contains('--type=') } | ForEach-Object { Stop-Process "
                                         "-Id $_.ProcessId -Force -ErrorAction SilentlyContinue }")
                              .arg(profileMatchExpression()));
        }

        // Owner of the IPv4 listener on 127.0.0.1:<port> (or 0.0.0.0), 0 if none.
        quint32 listenerPid(const int listenPort) {
#ifdef Q_OS_WIN
            ULONG size = 0;
            GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
            QByteArray buffer(static_cast<int>(size) + 4096, '\0');
            size = static_cast<ULONG>(buffer.size());
            auto* table = reinterpret_cast<MIB_TCPTABLE_OWNER_PID*>(buffer.data());
            if (GetExtendedTcpTable(table, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) != NO_ERROR) {
                return 0;
            }
            for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                const auto& row = table->table[i];
                if (ntohs(static_cast<u_short>(row.dwLocalPort)) != listenPort) continue;
                const quint32 address = ntohl(row.dwLocalAddr);
                if (address != 0x7F000001u && address != 0) continue;
                return row.dwOwningPid;
            }
#else
            Q_UNUSED(listenPort);
#endif
            return 0;
        }

        // Whether the DevTools port is PHANTOM's browser. The verdict per pid is
        // remembered: asking PowerShell about the same browser process on every
        // watchdog tick would cost a second each time.
        QString foreignPort() {
            static QMutex mutex;
            static QHash<QString, bool> known; // "<pid>|<profile>" -> ours
            const quint32 pid = listenerPid(port());
            if (pid == 0) return {};
            const QString key = QStringLiteral("%1|%2").arg(pid).arg(profileDir());
            bool ours = false;
            {
                QMutexLocker lock(&mutex);
                if (const auto it = known.constFind(key); it != known.constEnd()) {
                    ours = it.value();
                } else {
                    const QString answer = runPowerShell(
                        QStringLiteral("$p = Get-CimInstance Win32_Process -Filter \"ProcessId=%1\" | "
                                       "ForEach-Object { %2 }; if ($p) { 'yes' } else { 'no' }")
                            .arg(pid)
                            .arg(profileMatchExpression()));
                    if (answer.isEmpty()) return QObject::tr("could not tell who listens on port %1").arg(port());
                    ours = answer == QLatin1String("yes");
                    known.insert(key, ours);
                }
            }
            if (ours) return {};
            return QObject::tr("port %1 is taken by another program - change studio_browser_port "
                               "(PHANTOM browser port in Service checks)")
                .arg(port());
        }

        // Chromium holds <profile>\lockfile open without sharing while it runs.
        // The DevTools port closes before that, and an instance started in the
        // gap hands itself over to the dying one.
        bool profileUnlocked() {
            const QString lock = QDir(profileDir()).filePath(QStringLiteral("lockfile"));
#ifdef Q_OS_WIN
            const HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(lock).utf16()),
                                              GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                              FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE) {
                const DWORD error = GetLastError();
                return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
            }
            CloseHandle(handle);
            return true;
#else
            return true;
#endif
        }

        BrowserSessionCore::Fetch fetchCookies(const QString& url) {
            BrowserSessionCore::Fetch fetch;
            if (API::defaultClient == nullptr) {
                fetch.error = QObject::tr("the core is not running");
                return fetch;
            }
            bool rpcOK = false;
            const auto resp = API::defaultClient->BrowserCookies(&rpcOK, port(), url);
            if (!rpcOK) {
                fetch.error = QObject::tr("the core did not answer");
                return fetch;
            }
            if (!resp.error.value().empty()) {
                fetch.error = QString::fromStdString(resp.error.value());
                return fetch;
            }
            for (const auto& cookie : resp.cookies) {
                fetch.cookies.append({QString::fromStdString(cookie.name.value()),
                                      QString::fromStdString(cookie.value.value()),
                                      QString::fromStdString(cookie.domain.value())});
            }
            return fetch;
        }

        // One request from this machine, bypassing every proxy, with the
        // browser's session - the same request the check makes, minus the
        // server under test.
        BrowserSessionCore::Probe validate(const ServiceCheck& signedCheck) {
            BrowserSessionCore::Probe probe;
            QNetworkAccessManager manager;
            manager.setProxy(QNetworkProxy::NoProxy);
            manager.setTransferTimeout(qMax(3000, signedCheck.timeout_ms));
            QNetworkRequest request{QUrl(signedCheck.url)};
            for (const auto& [name, value] : signedCheck.ResolvedHeaders()) {
                if (name.isEmpty() || value.isEmpty()) continue;
                request.setRawHeader(name.toUtf8(), value.toUtf8());
            }
            const QString verb = signedCheck.method.trimmed().isEmpty() ? QStringLiteral("GET")
                                                                         : signedCheck.method.trimmed().toUpper();
            QNetworkReply* reply = manager.sendCustomRequest(request, verb.toUtf8(), signedCheck.body.toUtf8());
            QEventLoop loop;
            QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            probe.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            probe.body = reply->readAll().left(65536);
            if (probe.status == 0) probe.error = reply->errorString();
            reply->deleteLater();
            return probe;
        }

        BrowserSessionCore& core() {
            static BrowserSessionCore instance([] {
                BrowserSessionCore::Env env;
                env.cdpAlive = cdpAlive;
                env.launch = launch;
                env.close = closeBrowser;
                env.kill = killBrowser;
                env.profileUnlocked = profileUnlocked;
                env.minimize = minimizeBrowser;
                env.foreignPort = foreignPort;
                env.fetchCookies = fetchCookies;
                env.validate = validate;
                env.notifyLogin = [](const QString& text) {
                    logLine(text);
                    if (MW_dialog_message) MW_dialog_message(MwMessage::TrayNotice, {software_name, text});
                };
                env.log = logLine;
                env.nowMs = [] { return QDateTime::currentMSecsSinceEpoch(); };
                env.sleepMs = [](const int ms) { QThread::msleep(ms); };
                env.loginTimeoutMs = [] {
                    return qint64(qMax(1, dataManager->settingsRepo->studio_login_timeout_min)) * 60 * 1000;
                };
                // At least one watchdog interval, so its ticks do not ask Google
                // every time the session was proven a moment ago.
                env.validationTtlMs = [] {
                    return qMax<qint64>(60000, qint64(dataManager->settingsRepo->watchdog_interval_sec) * 1000 + 30000);
                };
                return env;
            }());
            return instance;
        }
    } // namespace

    QString BrowserSession::DefaultBrowserPath() {
        // The newest Playwright Chromium: chromium-<revision>, highest revision wins.
        const QDir root(QDir(localAppData()).filePath(QStringLiteral("ms-playwright")));
        int bestRevision = -1;
        QString best;
        for (const auto& dir : root.entryList({QStringLiteral("chromium-*")}, QDir::Dirs | QDir::NoDotAndDotDot)) {
            bool ok = false;
            const int revision = dir.mid(QStringLiteral("chromium-").size()).toInt(&ok);
            if (!ok || revision <= bestRevision) continue;
            const QString exe = root.filePath(dir + QStringLiteral("/chrome-win64/chrome.exe"));
            if (!QFileInfo::exists(exe)) continue;
            bestRevision = revision;
            best = exe;
        }
        return QDir::toNativeSeparators(best);
    }

    QString BrowserSession::DefaultProfileDir() {
        return QDir::toNativeSeparators(QDir(localAppData()).filePath(QStringLiteral("PHANTOM/studio-browser")));
    }

    BrowserSession::Resolved BrowserSession::Resolve(const ServiceCheck& check, const std::function<bool()>& stop,
                                                     const bool failFast) {
        Resolved resolved;
        resolved.check = std::make_shared<ServiceCheck>(check);
        if (!check.browser_session) return resolved;

        const auto result = core().Acquire(check, stop, failFast ? BrowserSessionCore::Mode::FailFast
                                                                  : BrowserSessionCore::Mode::Interactive);
        if (result.cancelled) {
            resolved.cancelled = true;
            return resolved;
        }
        if (!result.ok) {
            resolved.error = result.error;
            return resolved;
        }
        resolved.check->session_cookies = result.cookies;
        return resolved;
    }

    void BrowserSession::RefreshCookies(ServiceCheck& check) {
        if (!check.browser_session) return;
        auto cookies = core().Refresh(check.url);
        if (!cookies.isEmpty()) check.session_cookies = std::move(cookies);
    }

    QString BrowserSession::OpenForLogin() {
        return core().OpenLoginWindow();
    }
} // namespace Configs
