#pragma once

#include <QList>
#include <QString>
#include <QtGlobal>

namespace Sys {
    // One running process, as much of it as the OS is willing to tell this user.
    struct ProcessEntry {
        qint64 pid = 0;
        QString name; // executable file name, e.g. "opera.exe" — never empty for a listed entry
        QString path; // full executable path, empty when it cannot be read (permissions, race)
    };

    // Snapshot of the running processes, sorted by name then pid.
    //
    // Processes owned by other users are included when the OS exposes them, but their `path`
    // is often empty: reading it needs privileges the GUI does not have. Callers that build
    // routing rules must therefore cope with a path-less entry and fall back to the name.
    QList<ProcessEntry> ListRunningProcesses();
} // namespace Sys
