#pragma once

#include "include/database/entities/ServiceCheck.h"

#include <QByteArray>
#include <QList>
#include <QString>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>

// The parts of BrowserSession that need no database, no core and no window, so a
// Qt Test target can compile them on their own (tests/BrowserSessionTest.cpp).
// BrowserSession.cpp wires the real browser, RPC and network into them.
namespace Configs {
    namespace BrowserSessionHeaders {
        // Cookie domain rule: the host itself, or a dot-suffix of it.
        [[nodiscard]] bool DomainMatches(const QString& host, const QString& domain);

        // "SAPISIDHASH t_h SAPISID1PHASH t_h SAPISID3PHASH t_h",
        // h = sha1("<t> <SAPISID> <origin>") in lower-case hex.
        [[nodiscard]] QString Authorization(qint64 nowSecs, const QString& sapisid, const QString& origin);

        struct Built {
            QList<HeaderPair> headers;
            QString error;       // non-empty: no SAPISID cookie for the host
            int cookieCount = 0; // cookies that went into the Cookie header
        };

        // The check's stored headers with the session parts replaced by the
        // browser's: Cookie (the cookies for `url`'s host, joined "; "),
        // Authorization (SAPISIDHASH triple), Origin (`origin`, or AI Studio's
        // when empty) and X-Goog-AuthUser 0. X-Origin and Referer are dropped -
        // Google answers 400 "Origin doesn't match Host for XD3" to them. Every
        // other stored header (X-Goog-Api-Key, X-User-Agent, Content-Type...)
        // is kept as it is.
        [[nodiscard]] Built Build(const QList<HeaderPair>& stored, const QList<BrowserCookie>& cookies,
                                  const QString& url, const QString& origin, qint64 nowSecs);

        // A direct answer that says the session itself is dead: 401, or a body
        // naming missing/invalid credentials. Anything else - 200, a region
        // refusal, a 5xx - means the session was accepted.
        [[nodiscard]] bool IsDeadSessionAnswer(int status, const QByteArray& body);

        // Names only, for logs. Values never leave this process's memory.
        [[nodiscard]] QString DescribeCookies(const QList<BrowserCookie>& cookies);
    } // namespace BrowserSessionHeaders

    // The state machine behind BrowserSession::Resolve: make sure the browser is
    // up, take its cookies, prove them with one direct request and, when they
    // are dead, show the browser for a login and wait for the user.
    //
    // One instance is shared by every caller (pipeline, watchdog, the dialog):
    // only one of them drives the browser at a time and the others wait for its
    // outcome, so two callers never open two login windows. Everything that
    // touches the browser, the proof cache included, runs under that turn.
    class BrowserSessionCore {
    public:
        struct Fetch {
            QList<BrowserCookie> cookies;
            QString error;
        };
        struct Probe {
            int status = 0; // 0: no answer at all
            QByteArray body;
            QString error;
        };
        // Everything that touches the outside world, so tests can fake it.
        struct Env {
            std::function<bool()> cdpAlive;                   // DevTools port answers
            std::function<QString(bool visible)> launch;      // "" or why it could not start
            std::function<bool()> close;                      // Browser.close accepted?
            std::function<void()> kill;                       // last resort for an instance that will not exit
            std::function<bool()> profileUnlocked;            // <profile>\lockfile free (null: always)
            std::function<void()> minimize;                   // background instance: minimize, no activation
            // "" when the DevTools port is PHANTOM's own browser (its listener runs with
            // --user-data-dir=<PHANTOM profile>) or nobody listens; otherwise the error to
            // report. A foreign port is never closed, killed or read from. Null: always ours.
            std::function<QString()> foreignPort;
            std::function<Fetch(const QString& url)> fetchCookies;
            std::function<Probe(const ServiceCheck& signedCheck)> validate; // direct, no proxy
            std::function<void(const QString&)> notifyLogin;  // tray + log
            std::function<void(const QString&)> log;
            std::function<qint64()> nowMs;
            std::function<void(int ms)> sleepMs;
            std::function<qint64()> loginTimeoutMs;           // read per acquisition
            // A session proven this recently is not proven again (same SAPISID).
            // Null: one minute.
            std::function<qint64()> validationTtlMs;
            int startWaitMs = 10000;
            int closeWaitMs = 5000;
            int lockWaitMs = 10000;
            int pollMs = 500;
            // While a login window is open, the session is re-checked this often,
            // so a user who signs in and leaves the window open is not kept waiting.
            int loginPollMs = 20000;
        };

        struct Result {
            bool ok = false;
            bool cancelled = false;
            QString error;
            QList<BrowserCookie> cookies;
        };

        enum class Mode {
            // May open the login window and wait for the user (pipeline, dialog).
            Interactive,
            // Never opens the login window and never waits for a login or for
            // another caller's turn: a dead session is an immediate error
            // (watchdog). Starting the background browser is still allowed.
            FailFast,
        };

        explicit BrowserSessionCore(Env env) : env_(std::move(env)) {}

        // Blocking. `stop` returning true abandons this caller's wait (the login
        // window, if one is open, stays open).
        Result Acquire(const ServiceCheck& check, const std::function<bool()>& stop = {},
                       Mode mode = Mode::Interactive);

        // The dialog's manual "open browser for login": replaces a running
        // background instance with a visible one. Takes the same turn as
        // Acquire; a no-op when a login window is already open.
        QString OpenLoginWindow();

        // Cookies only, no launch and no validation: the per-batch refresh of a
        // long sweep. Empty on any trouble; the caller keeps what it had.
        QList<BrowserCookie> Refresh(const QString& url);

        // Message texts, exposed for the tests and the dialog.
        static QString LoginPromptText();
        static QString NotLoggedInText();

    private:
        enum class State { Alive, Dead, Error };
        struct Check {
            State state = State::Error;
            QString problem; // Dead: why; Error: what went wrong
            QList<BrowserCookie> cookies;
        };

        // Turn-taking. takeTurn returns false when `stop` fired or, in fail-fast
        // mode, when somebody else holds the turn.
        bool takeTurn(std::unique_lock<std::mutex>& lock, const std::function<bool()>& stop, bool failFast,
                      bool* cancelled);
        void releaseTurn(const Result& result);

        Result lead(const ServiceCheck& check, const std::function<bool()>& stop, Mode mode);
        Check checkSession(const ServiceCheck& check);
        bool waitFor(const std::function<bool()>& condition, int timeoutMs, const std::function<bool()>& stop);
        // Closes a running instance: Browser.close, then kill; then waits for the
        // profile lock to be released. "" on success, else why not (a foreign
        // port included, which is left alone).
        QString ensureClosed();
        QString foreignPort() const;
        // Starts the browser once the profile is free; one retry if the DevTools
        // port does not come up. "" on success.
        QString start(bool visible, const std::function<bool()>& stop);
        QString showLoginWindow(const std::function<bool()>& stop);
        qint64 ttlMs() const;

        Env env_;

        std::mutex mutex_;
        std::condition_variable changed_;
        bool busy_ = false;
        quint64 generation_ = 0;
        Result last_;
        // A login window is up (opened here or by the dialog). Nobody closes it;
        // cleared once the browser is gone.
        std::atomic<bool> loginWindowOpen_{false};
        // Only touched by the caller holding the turn.
        qint64 validatedAtMs_ = -1;
        QByteArray validatedKey_; // SHA-1 of the SAPISID that was proven, not the value
    };
} // namespace Configs
