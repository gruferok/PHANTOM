// v2: hot swap — NetGuard stub for platforms other than Windows.
// The Windows implementation lives in src/sys/windows/NetGuard.cpp; there is no
// WFP equivalent elsewhere, and the design (3.5) only asks for it on Windows.

#include "include/sys/NetGuard.h"

#ifndef Q_OS_WIN

namespace Configs_sys::NetGuard {

    bool Enabled() { return false; }

    bool IsHeld() { return false; }

    // The guard never applies off Windows (Enabled() is false there), so this
    // reports "nothing to hold" rather than a failed hold.
    bool Hold(const QString &) { return true; }

    void Release(const QString &) {}

} // namespace Configs_sys::NetGuard

#endif // !Q_OS_WIN
