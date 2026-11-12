#include "include/configs/zapret/ZapretManager.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QHostInfo>
#include <QNetworkProxy>
#include <QSslSocket>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include "include/database/ProfilesRepo.h"
#include "include/database/entities/RouteProfile.h"
#include "include/global/Configs.hpp"
#include "include/global/HTTPRequestHelper.hpp"
#include "include/global/Utils.hpp"
#include "include/sys/ProcessList.hpp"

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace Configs_zapret {
    namespace {
        // The bundle is pinned to a revision, and every file is checked against the hash seen at
        // that revision. A DPI-bypass helper is exactly the kind of binary that must not be
        // fetched blindly: it runs with administrator rights and loads a kernel driver.
        constexpr auto kBundleRepo = "bol-van/zapret-win-bundle";
        constexpr auto kBundleCommit = "9356768a7a1b42de089d2d4754d678f107d3b727";

        struct BinaryFile {
            const char* name;
            qint64 size;
            const char* sha256;
        };

        const QList<BinaryFile>& binaryFiles() {
            static const QList<BinaryFile> files = {
                {"winws.exe", 223232, "2DA71E80878DC270AC83F5893ECBB841F9752A57F1DA8FF9325636B4346BC632"},
                {"cygwin1.dll", 2954293, "103104A52E5293CE418944725DF19E2BF81AD9269B9A120D71D39028E821499B"},
                {"WinDivert.dll", 47616, "16ABD6A029E65557C6A309BEA7B13BF81FFF4E193567582E1CDDBF6719F323E0"},
                {"WinDivert64.sys", 94144, "8DA085332782708D8767BCACE5327A6EC7283C17CFB85E40B03CD2323A90DDC2"},
            };
            return files;
        }

        QString fileSha256(const QString& path) {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) return {};
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (!hash.addData(&f)) return {};
            return QString::fromLatin1(hash.result().toHex()).toUpper();
        }

        // Ranges that never need deforming: the local network, loopback and multicast. Keeping
        // them out of the filter means winws never even looks at LAN traffic.
        //
        // Each one is spelled already negated - "below the range or above it" rather than
        // "inside the range", to be joined with "and". WinDivert's filter grammar cannot negate
        // a parenthesised group: both "not (a or b)" and "!(a or b)" are refused when the filter
        // is opened, and "!" may only stand in front of a single boolean field such as loopback.
        const QStringList& outsidePrivateRanges() {
            static const QStringList clauses = {
                "(ip.DstAddr<10.0.0.0 or ip.DstAddr>10.255.255.255)",
                "(ip.DstAddr<172.16.0.0 or ip.DstAddr>172.31.255.255)",
                "(ip.DstAddr<192.168.0.0 or ip.DstAddr>192.168.255.255)",
                "(ip.DstAddr<127.0.0.0 or ip.DstAddr>127.255.255.255)",
                "(ip.DstAddr<169.254.0.0 or ip.DstAddr>169.254.255.255)",
                "(ip.DstAddr<224.0.0.0 or ip.DstAddr>239.255.255.255)",
            };
            return clauses;
        }

        QStringList portsToFilterList(const QString& raw) {
            QStringList res;
            for (const auto& part : raw.split(',', Qt::SkipEmptyParts)) {
                const QString p = part.trimmed();
                bool ok = false;
                const int value = p.toInt(&ok);
                if (ok && value > 0 && value <= 65535) res << QString::number(value);
            }
            return res;
        }

        // Server addresses of one profile, following a chain to every link it uses.
        void collectProfileAddresses(int profileId, QStringList& out, int depth = 0) {
            if (depth > 8) return; // a corrupted chain must not spin here
            auto profile = Configs::dataManager->profilesRepo->GetProfile(profileId);
            if (profile == nullptr) return;
            if (profile->type == "chain") {
                if (auto* chain = profile->Chain()) {
                    for (const int link : chain->list) collectProfileAddresses(link, out, depth + 1);
                }
                return;
            }
            if (profile->outbound == nullptr) return;
            const QString server = profile->outbound->server.trimmed();
            if (!server.isEmpty() && !out.contains(server)) out << server;
        }
    } // namespace

    ZapretManager* ZapretManager::Instance() {
        static ZapretManager* instance = new ZapretManager();
        return instance;
    }

    ZapretManager::ZapretManager(QObject* parent) : QObject(parent) {}

    QString ZapretManager::Dir() {
    // V-P10: never resolve paths from QDir::currentPath() — use the application
    // directory, which is stable regardless of launch context.
    return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath("zapret");
}
    QString ZapretManager::BinDir() { return QDir(Dir()).absoluteFilePath("bin"); }
    QString ZapretManager::WinwsPath() { return QDir(BinDir()).absoluteFilePath("winws.exe"); }
    QString ZapretManager::UserListPath() { return QDir(Dir()).absoluteFilePath("hosts-user.txt"); }
    QString ZapretManager::RuleListPath() { return QDir(Dir()).absoluteFilePath("hosts-rules.txt"); }
    QString ZapretManager::AutoListPath() { return QDir(Dir()).absoluteFilePath("hosts-auto.txt"); }

    QString ZapretManager::RemoteListPath(const QString& url) {
        // The name has to be stable per URL and safe as a file name; the hash gives both, and the
        // readable prefix keeps the folder navigable by a human.
        const QString host = QUrl(url).host().replace('.', '-');
        const QString digest = QString::fromLatin1(
            QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha256).toHex().left(8));
        return QDir(Dir()).absoluteFilePath(QString("hosts-%1-%2.txt").arg(host.isEmpty() ? "remote" : host, digest));
    }

    bool ZapretManager::BinariesPresent() {
        for (const auto& f : binaryFiles()) {
            if (!QFile::exists(QDir(BinDir()).absoluteFilePath(f.name))) return false;
        }
        return true;
    }

    QString ZapretManager::DownloadBinaries(const std::function<void(const QString&)>& progress) {
        QDir().mkpath(BinDir());
        for (const auto& f : binaryFiles()) {
            const QString target = QDir(BinDir()).absoluteFilePath(f.name);
            if (QFile::exists(target) && fileSha256(target) == QString(f.sha256)) {
                if (progress) progress(QObject::tr("%1: already present").arg(f.name));
                continue;
            }
            if (progress) progress(QObject::tr("Downloading %1...").arg(f.name));

            const QString url = QString("https://raw.githubusercontent.com/%1/%2/zapret-winws/%3")
                                    .arg(kBundleRepo, kBundleCommit, f.name);
            const auto resp = Configs_network::NetworkRequestHelper::HttpGet(url);
            if (!resp.error.isEmpty()) return QObject::tr("Could not download %1: %2").arg(f.name, resp.error);
            if (resp.data.size() != f.size)
                return QObject::tr("%1 has an unexpected size (%2 instead of %3); refusing to use it")
                    .arg(f.name).arg(resp.data.size()).arg(f.size);

            const QString got = QString::fromLatin1(
                QCryptographicHash::hash(resp.data, QCryptographicHash::Sha256).toHex()).toUpper();
            if (got != QString(f.sha256))
                return QObject::tr("%1 does not match its known checksum; refusing to use it").arg(f.name);

            QFile out(target);
            if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
                return QObject::tr("Could not write %1").arg(target);
            out.write(resp.data);
            out.close();
        }
        Configs::dataManager->settingsRepo->zapret_bin_commit = kBundleCommit;
        Configs::dataManager->settingsRepo->Save();
        if (progress) progress(QObject::tr("Done."));
        return {};
    }

    int ZapretManager::WriteRuleHosts(const std::shared_ptr<Configs::RouteProfile>& profile) {
        QDir().mkpath(Dir());
        QStringList hosts;
        if (profile != nullptr) {
            for (const auto& rule : profile->Rules) {
                if (rule->outboundID != Configs::zapretID || rule->action != "route") continue;
                // winws matches a listed name and everything under it, so an exact-domain rule
                // and a suffix rule land in the same list without translation.
                for (const auto& d : rule->domain) if (!hosts.contains(d)) hosts << d;
                for (const auto& d : rule->domain_suffix) if (!hosts.contains(d)) hosts << d;
                for (const auto& d : rule->domain_keyword) if (!hosts.contains(d)) hosts << d;
            }
        }
        QFile f(RuleListPath());
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 0;
        f.write(hosts.join('\n').toUtf8());
        if (!hosts.isEmpty()) f.write("\n");
        f.close();
        return static_cast<int>(hosts.size());
    }

    QStringList ZapretManager::ExcludedAddresses() {
        QStringList servers;
        const int startedId = Configs::dataManager->settingsRepo->started_id;
        if (startedId >= 0) collectProfileAddresses(startedId, servers);

        QStringList addresses;
        for (const auto& server : servers) {
            QHostAddress direct(server);
            if (!direct.isNull()) {
                if (!addresses.contains(server)) addresses << server;
                continue;
            }
            // A profile may name its server by domain; the filter needs addresses, so resolve it
            // once at start. An unresolvable name is skipped rather than fatal: the run is still
            // useful, it just deforms one more destination than needed.
            // V-P11: never block on synchronous DNS — lookupHost with a bounded
            // event loop so an unresponsive server cannot hang startup.
            QHostInfo info;
            {
                QEventLoop loop;
                QTimer timer;
                timer.setSingleShot(true);
                QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
                QHostInfo::lookupHost(server, [&info, &loop](const QHostInfo &hostInfo) {
                    info = hostInfo;
                    loop.quit();
                });
                timer.start(5000);
                loop.exec();
            }
            for (const auto& addr : info.addresses()) {
                if (addr.protocol() != QAbstractSocket::IPv4Protocol) continue;
                const QString s = addr.toString();
                if (!addresses.contains(s)) addresses << s;
            }
        }
        return addresses;
    }

    const QList<StrategyPreset>& ZapretManager::Presets() {
        static const QList<StrategyPreset> presets = {
            {"fake_ttl", "fake (ttl 6)", QObject::tr("DPI that reads only the first packet"),
             "--dpi-desync=fake --dpi-desync-ttl=6", "--dpi-desync=fake --dpi-desync-repeats=6"},
            {"fake_split2", "fake + split2", QObject::tr("SNI read across a segment boundary"),
             "--dpi-desync=fake,split2 --dpi-desync-split-pos=1", "--dpi-desync=fake --dpi-desync-repeats=6"},
            {"fake_disorder2", "fake + disorder2", QObject::tr("reassembly that trusts arrival order"),
             "--dpi-desync=fake,disorder2 --dpi-desync-split-pos=1", "--dpi-desync=fake --dpi-desync-repeats=6"},
            {"split2_seqovl", "split2 + seqovl", QObject::tr("sequence overlap"),
             "--dpi-desync=split2 --dpi-desync-split-seqovl=1 --dpi-desync-split-pos=3", ""},
            {"fakedsplit_md5", "fakedsplit + md5sig", QObject::tr("DPI that verifies the TCP signature"),
             "--dpi-desync=fakedsplit --dpi-desync-split-pos=2 --dpi-desync-fooling=md5sig", ""},
            {"fake_badseq", "fake + badseq", QObject::tr("DPI that follows sequence numbers"),
             "--dpi-desync=fake --dpi-desync-fooling=badseq", "--dpi-desync=fake --dpi-desync-repeats=6"},
        };
        return presets;
    }

    StrategyPreset ZapretManager::PresetById(const QString& id) {
        for (const auto& p : Presets()) {
            if (p.id == id) return p;
        }
        return Presets().first();
    }

    QStringList ZapretManager::BuildArguments(QString* error) const {
        const auto& settings = *Configs::dataManager->settingsRepo;

        QStringList lists;
        const auto addListIfUseful = [&lists](const QString& path) {
            QFileInfo info(path);
            if (info.exists() && info.size() > 0) lists << path;
        };
        addListIfUseful(UserListPath());
        addListIfUseful(RuleListPath());
        for (const auto& url : settings.zapret_lists) addListIfUseful(RemoteListPath(url));

        return BuildArgumentsWith(settings.zapret_strategy_id, lists, settings.zapret_autolist, error);
    }

    QStringList ZapretManager::BuildArgumentsWith(const QString& presetId, const QStringList& listFiles,
                                                  bool autoList, QString* error) const {
        const auto& settings = *Configs::dataManager->settingsRepo;
        const auto setError = [error](const QString& text) {
            if (error) *error = text;
            return QStringList{};
        };

        if (!BinariesPresent()) return setError(QObject::tr("winws is not downloaded yet."));

        const QStringList tcpPorts = portsToFilterList(settings.zapret_ports_tcp);
        const QStringList udpPorts = portsToFilterList(settings.zapret_ports_udp);
        if (tcpPorts.isEmpty() && udpPorts.isEmpty())
            return setError(QObject::tr("No ports to work on: set at least one TCP or UDP port."));

        // Host lists. Running without one would apply the strategy to every connection this
        // machine makes, which is never what the user asked for, so an empty set is refused.
        const QStringList lists = listFiles;
        if (lists.isEmpty() && !autoList)
            return setError(QObject::tr("All host lists are empty: add a domain, enable a list, "
                                        "or turn on the self-learning list."));

        // WinDivert filter. Everything the tunnel itself talks to is excluded: deforming the
        // packets that carry the tunnel would break it, or give it a recognisable signature.
        QStringList portClauses;
        for (const auto& p : tcpPorts) portClauses << QString("tcp.DstPort==%1").arg(p);
        for (const auto& p : udpPorts) portClauses << QString("udp.DstPort==%1").arg(p);

        // "outbound and !loopback" says what zapret does: it deforms packets on their way out,
        // and an answer coming back is nothing it can rewrite.
        QString filter = "outbound and !loopback and (" + portClauses.join(" or ") + ")";

        // Exclusions are conjunctions of already-negated tests, never a negated group - see
        // outsidePrivateRanges(). None of this is caught by --dry-run, which reads the command
        // line without ever asking the driver whether the filter compiles; a bad one only shows
        // up as winws leaving with code 87 the moment it really starts.
        QStringList outsideV4 = outsidePrivateRanges();
        QStringList outsideV6;
        for (const auto& address : ExcludedAddresses()) {
            if (QHostAddress(address).protocol() == QAbstractSocket::IPv6Protocol)
                outsideV6 << QString("ipv6.DstAddr!=%1").arg(address);
            else
                outsideV4 << QString("ip.DstAddr!=%1").arg(address);
        }
        // Guarded by "ipv6 or": ip.DstAddr does not exist in an IPv6 packet, so every test on it
        // reads false there. Without the guard the address exclusions would not spare the private
        // ranges, they would drop IPv6 out of the filter altogether.
        filter += " and (ipv6 or (" + outsideV4.join(" and ") + "))";
        if (!outsideV6.isEmpty()) filter += " and (ip or (" + outsideV6.join(" and ") + "))";

        const StrategyPreset preset = PresetById(presetId);

        QStringList args;
        args << "--wf-raw=" + filter;

        const auto appendLists = [&args, &lists, autoList] {
            for (const auto& l : lists) args << "--hostlist=" + l;
            if (autoList) args << "--hostlist-auto=" + AutoListPath();
        };

        if (!tcpPorts.isEmpty()) {
            args << "--filter-tcp=" + tcpPorts.join(',');
            appendLists();
            args << preset.tcpArgs.split(' ', Qt::SkipEmptyParts);
        }
        if (!udpPorts.isEmpty() && !preset.udpArgs.isEmpty()) {
            if (!args.isEmpty() && !tcpPorts.isEmpty()) args << "--new";
            args << "--filter-udp=" + udpPorts.join(',');
            appendLists();
            args << preset.udpArgs.split(' ', Qt::SkipEmptyParts);
        }
        return args;
    }

    QString ZapretManager::Verify(const QStringList& arguments) const {
        if (arguments.isEmpty()) return QObject::tr("Nothing to verify.");
        QProcess check;
        check.setProgram(WinwsPath());
        check.setWorkingDirectory(BinDir());
        check.setArguments(QStringList{"--dry-run"} + arguments);
        check.setProcessChannelMode(QProcess::MergedChannels);
        check.start();
        if (!check.waitForStarted(5000)) return QObject::tr("winws could not be started.");
        if (!check.waitForFinished(15000)) {
            check.kill();
            return QObject::tr("winws did not answer in time.");
        }
        if (check.exitCode() == 0) return {};
        return QString::fromLocal8Bit(check.readAll()).trimmed();
    }

    void ZapretManager::wireProcess() {
        const auto take = [this](const QByteArray& raw) {
            for (const auto& line : QString::fromLocal8Bit(raw).split('\n', Qt::SkipEmptyParts)) {
                const QString text = line.trimmed();
                if (text.isEmpty()) continue;
                recentOutput << text;
                while (recentOutput.size() > 20) recentOutput.removeFirst();
                if (MW_show_log) MW_show_log("[zapret] " + text);
            }
        };
        connect(process, &QProcess::readyReadStandardOutput, this, [this, take] {
            take(process->readAllStandardOutput());
        });
        connect(process, &QProcess::readyReadStandardError, this, [this, take] {
            take(process->readAllStandardError());
        });
        connect(process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
            const bool quick = QDateTime::currentMSecsSinceEpoch() - lastStartMs < 3000;
            if (MW_show_log) MW_show_log(QObject::tr("[zapret] stopped, exit code %1").arg(code));
            // Dying this fast is never the driver's mood: winws was refused something and said
            // why on its way out. --dry-run cannot see these failures - it validates the command
            // line without ever asking WinDivert whether the filter can be opened - so this is
            // the only place the reason is ever stated. Repeat it where it will be read.
            if (quick && code != 0 && !recentOutput.isEmpty() && MW_show_log) {
                MW_show_log(QObject::tr("[zapret] it did not get as far as working: %1")
                                    .arg(recentOutput.last()));
                if (!lastFilter.isEmpty())
                    MW_show_log(QObject::tr("[zapret] the filter it was refused: %1").arg(lastFilter));
            }
            // A helper that dies instantly, over and over, is misconfigured rather than unlucky.
            // Say so once and stay down instead of hammering the driver.
            if (quick && ++consecutiveFailures >= 3) {
                consecutiveFailures = 0;
                Configs::dataManager->settingsRepo->zapret_enable = false;
                Configs::dataManager->settingsRepo->Save();
                if (MW_show_log) MW_show_log(QObject::tr("[zapret] keeps failing at startup, turning it off"));
            }
            emit stateChanged();
        });
    }

    void ZapretManager::endStrayWinws() {
#ifdef Q_OS_WIN
        const QString mine = QFileInfo(WinwsPath()).absoluteFilePath();
        for (const auto& entry : Sys::ListRunningProcesses()) {
            if (entry.name.compare("winws.exe", Qt::CaseInsensitive) != 0) continue;
            // Only ever our own copy, by full path. A winws somewhere else belongs to somebody
            // else's setup, and a path we were not allowed to read is not evidence of anything.
            if (entry.path.isEmpty()) continue;
            if (QFileInfo(entry.path).absoluteFilePath().compare(mine, Qt::CaseInsensitive) != 0) continue;
            if (HANDLE handle = OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(entry.pid))) {
                const bool ended = TerminateProcess(handle, 1) != 0;
                CloseHandle(handle);
                if (ended && MW_show_log)
                    MW_show_log(QObject::tr("[zapret] ended a winws left over from an earlier run, pid %1")
                                        .arg(entry.pid));
            }
        }
#endif
    }

    bool ZapretManager::Start(QString* error) {
        if (IsRunning()) return true;
        // Nothing of ours is running, so any winws of ours still alive is an orphan.
        endStrayWinws();
        if (!Configs::IsAdmin()) {
            if (error) *error = QObject::tr("Zapret needs administrator rights: the WinDivert driver "
                                            "cannot be loaded without them.");
            return false;
        }

        QString buildError;
        const QStringList args = BuildArguments(&buildError);
        if (args.isEmpty()) {
            if (error) *error = buildError;
            return false;
        }
        // Verified before the driver sees a single packet: a bad strategy is a typo, and a typo
        // should not turn into broken traffic.
        const QString invalid = Verify(args);
        if (!invalid.isEmpty()) {
            if (error) *error = QObject::tr("winws rejected these parameters:\n") + invalid;
            return false;
        }

        if (process == nullptr) {
            process = new QProcess(this);
            wireProcess();
        }
        process->setProgram(WinwsPath());
        process->setWorkingDirectory(BinDir());
        process->setArguments(args);
        recentOutput.clear();
        lastFilter = args.first().startsWith("--wf-raw=") ? args.first().mid(9) : QString();
        lastStartMs = QDateTime::currentMSecsSinceEpoch();
        process->start();
        if (!process->waitForStarted(5000)) {
            if (error) *error = QObject::tr("winws could not be started.");
            return false;
        }
        if (MW_show_log) MW_show_log(QObject::tr("[zapret] started, pid %1").arg(process->processId()));
        emit stateChanged();
        return true;
    }

    void ZapretManager::Stop() {
        if (!IsRunning()) return;
        consecutiveFailures = 0;
        process->terminate();
        if (!process->waitForFinished(3000)) {
            process->kill();
            // kill() only asks the system to end it and returns. Every restart goes Stop() then
            // Start(), and Start() sees a process that is still officially running, decides
            // there is nothing to do and returns success - leaving winws dead and the tab
            // saying it is stopped, with nothing in the log but an exit code.
            process->waitForFinished(2000);
        }
        emit stateChanged();
    }

    bool ZapretManager::IsRunning() const {
        return process != nullptr && process->state() != QProcess::NotRunning;
    }

    qint64 ZapretManager::ProcessId() const { return IsRunning() ? process->processId() : 0; }

    bool ZapretManager::ProbeHost(const QString& host, int timeoutMs) {
        QSslSocket socket;
        socket.setProxy(QNetworkProxy::NoProxy); // the probe must be direct or it measures nothing
        socket.connectToHostEncrypted(host, 443);
        return socket.waitForEncrypted(timeoutMs);
    }

    QList<ZapretManager::ProbeResult> ZapretManager::ProbeStrategies(
        const QString& host, int attempts, const std::function<void(const QString&)>& progress) {
        QList<ProbeResult> results;
        if (attempts < 1) attempts = 3;

        const auto say = [&progress](const QString& text) { if (progress) progress(text); };

        if (!BinariesPresent()) {
            say(QObject::tr("winws is not downloaded yet."));
            return results;
        }

        // The probe list holds only the host under test, so a preset is judged on that host alone
        // and the user's own lists stay untouched.
        const QString probeList = QDir(Dir()).absoluteFilePath("hosts-probe.txt");
        QDir().mkpath(Dir());
        {
            QFile f(probeList);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                say(QObject::tr("Could not write the probe list."));
                return results;
            }
            f.write(host.trimmed().toUtf8() + "\n");
        }

        say(QObject::tr("Baseline: checking %1 without zapret...").arg(host));
        int baseline = 0;
        for (int i = 0; i < attempts; ++i) if (ProbeHost(host)) ++baseline;
        say(QObject::tr("Baseline: %1 of %2 succeeded.").arg(baseline).arg(attempts));
        if (baseline == attempts) {
            // Nothing to fix here. Saying so is more useful than picking a preset at random and
            // letting the user believe it did something.
            say(QObject::tr("%1 already opens without zapret, so this host cannot tell the "
                            "strategies apart. Pick a host that is actually blocked.").arg(host));
            results.append({QString(), QObject::tr("no bypass needed"), baseline, attempts});
            return results;
        }

        for (const auto& preset : Presets()) {
            QString error;
            const QStringList args = BuildArgumentsWith(preset.id, {probeList}, false, &error);
            if (args.isEmpty()) {
                say(QObject::tr("%1: skipped (%2)").arg(preset.label, error));
                continue;
            }
            if (const QString invalid = Verify(args); !invalid.isEmpty()) {
                say(QObject::tr("%1: winws rejected the parameters").arg(preset.label));
                continue;
            }

            QProcess probe;
            probe.setProgram(WinwsPath());
            probe.setWorkingDirectory(BinDir());
            probe.setArguments(args);
            probe.start();
            if (!probe.waitForStarted(5000)) {
                say(QObject::tr("%1: winws could not be started").arg(preset.label));
                continue;
            }
            QThread::msleep(700); // let the filter attach before the first handshake

            int ok = 0;
            for (int i = 0; i < attempts; ++i) if (ProbeHost(host)) ++ok;

            probe.terminate();
            if (!probe.waitForFinished(3000)) probe.kill();

            say(QObject::tr("%1: %2 of %3").arg(preset.label).arg(ok).arg(attempts));
            results.append({preset.id, preset.label, ok, attempts});
            if (ok == attempts) break; // a clean sweep is enough; no reason to keep the user waiting
        }

        return results;
    }

    void ZapretManager::Shutdown() {
        shuttingDown = true;
        Stop();
    }

    void ZapretManager::SyncWithSettings() {
        // Tearing the application down queues a stop of the running profile, which syncs zapret
        // in its turn - late enough to start winws again after it was stopped for good.
        if (shuttingDown) return;
        const auto& settings = *Configs::dataManager->settingsRepo;
        if (!settings.zapret_enable) {
            Stop();
            return;
        }
        if (IsRunning()) {
            // Restart so that the filter picks up the addresses of the profile now running.
            Stop();
        }
        QString error;
        if (!Start(&error) && !error.isEmpty() && MW_show_log) MW_show_log("[zapret] " + error);
    }
} // namespace Configs_zapret
