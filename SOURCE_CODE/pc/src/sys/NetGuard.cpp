// v2: hot swap — NetGuard stub for platforms other than Windows.
// The Windows implementation lives in src/sys/windows/NetGuard.cpp; there is no
// WFP equivalent elsewhere, and the design (3.5) only asks for it on Windows.

#include "include/sys/NetGuard.h"

#ifndef Q_OS_WIN

namespace Configs_sys::NetGuard {

    bool Enabled() { return false; }

    bool IsHeld() { return false; }

    // V2-301: no hold mechanism exists on this platform (the guard is a
    // Windows-only design, see the header). Returning true keeps restarts
    // working; the registry carries the platform gap as its own line —
    // "no guard at all on non-Windows" — rather than hiding it here.
    bool Hold(const QString &) { return true; }

    void Release(const QString &) {}

} // namespace Configs_sys::NetGuard

#endif // !Q_OS_WIN
