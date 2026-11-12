#include "include/sys/ProcessList.hpp"

#include <algorithm>

#if defined(Q_OS_WIN)
#include <windows.h>
#include <tlhelp32.h>
#elif defined(Q_OS_MACOS)
#include <libproc.h>
#include <sys/sysctl.h>
#include <vector>
#else // Linux / other POSIX
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#endif

namespace Sys {
#if defined(Q_OS_WIN)
    QList<ProcessEntry> ListRunningProcesses() {
        QList<ProcessEntry> res;
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return res;

        PROCESSENTRY32W entry;
        entry.dwSize = sizeof(entry);
        if (Process32FirstW(snapshot, &entry)) {
            do {
                ProcessEntry p;
                p.pid = static_cast<qint64>(entry.th32ProcessID);
                p.name = QString::fromWCharArray(entry.szExeFile);
                if (p.name.isEmpty()) continue;

                // The full path needs a handle; system processes deny it even to an admin,
                // so a failure here is normal and leaves `path` empty rather than dropping
                // the process from the list.
                if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID)) {
                    wchar_t buf[MAX_PATH * 2];
                    DWORD size = static_cast<DWORD>(MAX_PATH * 2);
                    if (QueryFullProcessImageNameW(h, 0, buf, &size)) p.path = QString::fromWCharArray(buf, size);
                    CloseHandle(h);
                }
                res << p;
            } while (Process32NextW(snapshot, &entry));
        }
        CloseHandle(snapshot);
#elif defined(Q_OS_MACOS)
    QList<ProcessEntry> ListRunningProcesses() {
        QList<ProcessEntry> res;
        int count = proc_listpids(PROC_ALL_PIDS, 0, nullptr, 0);
        if (count <= 0) return res;
        std::vector<pid_t> pids(static_cast<size_t>(count) / sizeof(pid_t) + 64, 0);
        count = proc_listpids(PROC_ALL_PIDS, 0, pids.data(), static_cast<int>(pids.size() * sizeof(pid_t)));
        if (count <= 0) return res;
        const size_t n = static_cast<size_t>(count) / sizeof(pid_t);
        for (size_t i = 0; i < n && i < pids.size(); ++i) {
            if (pids[i] <= 0) continue;
            char buf[PROC_PIDPATHINFO_MAXSIZE];
            ProcessEntry p;
            p.pid = static_cast<qint64>(pids[i]);
            if (proc_pidpath(pids[i], buf, sizeof(buf)) > 0) {
                p.path = QString::fromUtf8(buf);
                p.name = p.path.section('/', -1);
            } else {
                char nameBuf[2 * MAXCOMLEN + 1];
                if (proc_name(pids[i], nameBuf, sizeof(nameBuf)) > 0) p.name = QString::fromUtf8(nameBuf);
            }
            if (p.name.isEmpty()) continue;
            res << p;
        }
#else // Linux / other POSIX
    QList<ProcessEntry> ListRunningProcesses() {
        QList<ProcessEntry> res;
        QDir proc(QStringLiteral("/proc"));
        const auto entries = proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::NoSort);
        for (const QString& dirName : entries) {
            bool isPid = false;
            const qint64 pid = dirName.toLongLong(&isPid);
            if (!isPid || pid <= 0) continue;

            ProcessEntry p;
            p.pid = pid;
            // /proc/<pid>/exe is a symlink readable only for our own processes; comm always is.
            const QString link = QFile::symLinkTarget(QStringLiteral("/proc/%1/exe").arg(pid));
            if (!link.isEmpty()) {
                p.path = link;
                p.name = QFileInfo(link).fileName();
            } else {
                QFile comm(QStringLiteral("/proc/%1/comm").arg(pid));
                if (comm.open(QIODevice::ReadOnly)) p.name = QString::fromUtf8(comm.readAll()).trimmed();
            }
            if (p.name.isEmpty()) continue;
            res << p;
        }
#endif
        std::sort(res.begin(), res.end(), [](const ProcessEntry& a, const ProcessEntry& b) {
            const int byName = QString::compare(a.name, b.name, Qt::CaseInsensitive);
            if (byName != 0) return byName < 0;
            return a.pid < b.pid;
        });
        return res;
    }
} // namespace Sys
