#pragma once

#include "include/database/entities/ServiceCheck.h"

#include <QString>

#include <functional>
#include <memory>

namespace Configs {
    // PHANTOM's own Chromium as the source of a Google session for checks with
    // browser_session set.
    //
    // A Cookie pasted into a check dies within about half an hour: Google
    // rotates __Secure-*PSIDTS and SIDCC, and the pasted copy is left behind.
    // The browser that holds the session keeps it fresh, so the cookies are
    // read out of it over DevTools (core RPC BrowserCookies) right before use.
    //
    // Everything is automatic: the browser is started minimized when needed,
    // the session is proven with one direct request, and a dead one opens the
    // browser visibly for a login - the caller waits (Stop cancels it) until
    // the user closes the browser, then it is checked again; up to
    // studio_login_timeout_min minutes. The state machine is BrowserSessionCore.
    class BrowserSession {
    public:
        struct Resolved {
            // A copy of the check carrying the browser's cookies (session_cookies).
            std::shared_ptr<ServiceCheck> check;
            QString error;          // the run must stop with this; never pass servers on it
            bool cancelled = false; // `stop` said so; the caller is stopping anyway
        };

        // Blocking; never call on the UI thread (it may wait for a login). A
        // check without browser_session comes back unchanged. `failFast` never
        // opens the login window and never waits for one: a dead session is an
        // immediate error (the watchdog's mode; the pipeline and the dialog own
        // the prompt).
        static Resolved Resolve(const ServiceCheck& check, const std::function<bool()>& stop = {},
                                bool failFast = false);

        // Re-reads the cookies between batches of a long sweep. No launch, no
        // login, no waiting: on any trouble the check keeps what it had.
        static void RefreshCookies(ServiceCheck& check);

        // The dialog's "Open browser for login": the browser, visible, at AI
        // Studio. Blocking for up to a few seconds; call off the UI thread.
        static QString OpenForLogin();

        static QString DefaultBrowserPath();
        static QString DefaultProfileDir();
    };
} // namespace Configs
