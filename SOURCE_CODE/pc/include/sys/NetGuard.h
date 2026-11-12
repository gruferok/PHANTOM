#pragma once

#include <QString>

// v2: hot swap — traffic hold (kill switch) while the core is down.
//
// docs/superpowers/specs/2026-09-14-hot-swap-design.md, 3.5.
//
// A full restart of the core tears the Tun adapter, its routes and sing-tun's
// own WFP filters down with it; between Stop and the next Start every
// application reaches the internet directly. NetGuard closes that window from
// the GUI process: its own *dynamic* WFP session survives a core crash and a
// core restart, and disappears together with PHANTOM.exe — so a PHANTOM that
// fails to come up can never leave the machine without network.
//
// Filters (sublayer at maximum weight, on ALE_AUTH_CONNECT_V4 and _V6):
//   weight 13  PERMIT  app id of PhantomCore.exe
//   weight 12  PERMIT  loopback (remote 127.0.0.0/8, ::1)
//   weight 11  BLOCK   everything else
// PHANTOM.exe itself is deliberately NOT permitted: a subscription update
// landing in the middle of a restart would otherwise leave directly.
//
// Hold/Release are idempotent and safe from any thread. A safety timer
// (`guard_hold_timeout_sec`) releases the hold on its own, so a restart that
// never finishes cannot strand the machine.
namespace Configs_sys::NetGuard {

    // True when the guard would engage at all: Windows, tun mode and strict
    // route. Without strict route hermeticity was never asked for.
    bool Enabled();

    // Engage the block. No-op when already held or when !Enabled().
    //
    // v3 (V2-301): returns whether traffic is actually held now. `true` also
    // covers "the guard was never required" (!Enabled()), because nothing was
    // promised in that case; `false` means a hold was required and WFP refused,
    // and the caller must not carry on with a restart that silently leaks.
    bool Hold(const QString &reason);

    // Lift the block. No-op when not held.
    void Release(const QString &reason);

    bool IsHeld();

} // namespace Configs_sys::NetGuard
