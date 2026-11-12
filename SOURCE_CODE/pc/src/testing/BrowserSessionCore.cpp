#include "include/testing/BrowserSessionCore.h"

#include <QCryptographicHash>
#include <climits>
#include <QObject>
#include <QStringList>
#include <QUrl>

namespace Configs {
    namespace {
        const QString kDefaultOrigin = QStringLiteral("https://aistudio.google.com");

        bool nameIn(const QString& name, const QStringList& names) {
            for (const auto& candidate : names) {
                if (name.compare(candidate, Qt::CaseInsensitive) == 0) return true;
            }
            return false;
        }

        QString sapisidOf(const QList<BrowserCookie>& cookies) {
            for (const auto& cookie : cookies) {
                if (cookie.name == QLatin1String("SAPISID") && !cookie.value.isEmpty()) return cookie.value;
            }
            return {};
        }
    } // namespace

    namespace BrowserSessionHeaders {
        bool DomainMatches(const QString& host, const QString& domain) {
            const QString h = host.toLower();
            QString d = domain.toLower();
            if (d.startsWith(QLatin1Char('.'))) d = d.mid(1);
            if (d.isEmpty() || h.isEmpty()) return false;
            return h == d || h.endsWith(QLatin1Char('.') + d);
        }

        QString Authorization(const qint64 nowSecs, const QString& sapisid, const QString& origin) {
            const QString stamp = QString::number(nowSecs);
            const QString material = QStringLiteral("%1 %2 %3").arg(stamp, sapisid, origin);
            const QString digest = QString::fromLatin1(
                QCryptographicHash::hash(material.toUtf8(), QCryptographicHash::Sha1).toHex());
            return QStringLiteral("SAPISIDHASH %1_%2 SAPISID1PHASH %1_%2 SAPISID3PHASH %1_%2").arg(stamp, digest);
        }

        Built Build(const QList<HeaderPair>& stored, const QList<BrowserCookie>& cookies, const QString& url,
                    const QString& origin, const qint64 nowSecs) {
            Built built;
            const QString host = QUrl(url).host();

            QStringList pairs;
            QList<BrowserCookie> forHost;
            for (const auto& cookie : cookies) {
                if (cookie.name.isEmpty() || !DomainMatches(host, cookie.domain)) continue;
                forHost.append(cookie);
                pairs << cookie.name + QLatin1Char('=') + cookie.value;
            }
            const QString sapisid = sapisidOf(forHost);
            if (sapisid.isEmpty()) {
                built.error = BrowserSessionCore::NotLoggedInText();
                return built;
            }

            // Replaced by the browser's session. X-Origin and Referer go too: with
            // them Google answers 400 "Origin doesn't match Host for XD3".
            static const QStringList replaced = {
                QStringLiteral("Cookie"),          QStringLiteral("Authorization"),
                QStringLiteral("X-Goog-AuthUser"), QStringLiteral("Origin"),
                QStringLiteral("X-Origin"),        QStringLiteral("Referer"),
            };
            for (const auto& header : stored) {
                if (nameIn(header.first.trimmed(), replaced)) continue;
                built.headers.append(header);
            }

            const QString effectiveOrigin = origin.trimmed().isEmpty() ? kDefaultOrigin : origin.trimmed();
            built.headers.append({QStringLiteral("Cookie"), pairs.join(QStringLiteral("; "))});
            built.headers.append({QStringLiteral("Authorization"), Authorization(nowSecs, sapisid, effectiveOrigin)});
            built.headers.append({QStringLiteral("Origin"), effectiveOrigin});
            built.headers.append({QStringLiteral("X-Goog-AuthUser"), QStringLiteral("0")});
            built.cookieCount = static_cast<int>(pairs.size());
            return built;
        }

        bool IsDeadSessionAnswer(const int status, const QByteArray& body) {
            if (status == 401) return true;
            if (body.contains("CREDENTIALS_MISSING")) return true;
            if (body.contains("SESSION_COOKIE_INVALID")) return true;
            return body.toLower().contains("invalid authentication credentials");
        }

        QString DescribeCookies(const QList<BrowserCookie>& cookies) {
            QStringList names;
            for (const auto& cookie : cookies) names << cookie.name;
            return QStringLiteral("%1 (%2)").arg(cookies.size()).arg(names.join(QStringLiteral(", ")));
        }
    } // namespace BrowserSessionHeaders

    QString BrowserSessionCore::LoginPromptText() {
        return QObject::tr("The Google session in the PHANTOM browser is invalid - sign in to your account "
                           "or reload the page, then close the browser");
    }

    QString BrowserSessionCore::NotLoggedInText() {
        return QObject::tr("The PHANTOM browser is not signed in to Google - press \"Open browser for login\"");
    }


    namespace {
        BrowserSessionCore::Result failed(const QString& error) {
            BrowserSessionCore::Result r;
            r.error = error;
            return r;
        }
        BrowserSessionCore::Result cancelledResult() {
            BrowserSessionCore::Result r;
            r.cancelled = true;
            return r;
        }
        BrowserSessionCore::Result alive(const QList<BrowserCookie>& cookies) {
            BrowserSessionCore::Result r;
            r.ok = true;
            r.cookies = cookies;
            return r;
        }
        QString portError(const int seconds) {
            return QObject::tr("The PHANTOM browser did not open its DevTools port within %1 s "
                               "(is the same profile already open without it?)")
                .arg(seconds);
        }
    } // namespace

    qint64 BrowserSessionCore::ttlMs() const {
        return env_.validationTtlMs ? env_.validationTtlMs() : 60000;
    }

    bool BrowserSessionCore::waitFor(const std::function<bool()>& condition, const int timeoutMs,
                                     const std::function<bool()>& stop) {
        const qint64 start = env_.nowMs();
        for (;;) {
            if (condition()) return true;
            if (stop && stop()) return false;
            if (env_.nowMs() - start >= timeoutMs) return false;
            env_.sleepMs(env_.pollMs);
        }
    }

    QString BrowserSessionCore::foreignPort() const {
        return env_.foreignPort ? env_.foreignPort() : QString();
    }

    QString BrowserSessionCore::ensureClosed() {
        const QString notExited =
            QObject::tr("The PHANTOM browser did not exit, so the login window cannot be opened");
        if (env_.cdpAlive()) {
            // Only ever our own browser: a port somebody else listens on is theirs.
            if (const QString foreign = foreignPort(); !foreign.isEmpty()) return foreign;
            const bool accepted = env_.close && env_.close();
            bool gone = accepted && waitFor([this] { return !env_.cdpAlive(); }, env_.closeWaitMs, {});
            if (!gone && env_.kill) {
                if (env_.log) env_.log(QObject::tr("The PHANTOM browser did not close; terminating it."));
                env_.kill();
                gone = waitFor([this] { return !env_.cdpAlive(); }, env_.closeWaitMs, {});
            }
            if (!gone) return notExited;
        }
        // The DevTools port closes before the process has let go of its profile;
        // a new instance started in between hands itself to the dying one.
        if (env_.profileUnlocked && !waitFor(env_.profileUnlocked, env_.lockWaitMs, {})) {
            return QObject::tr("The PHANTOM browser profile is still locked by another instance");
        }
        return {};
    }

    QString BrowserSessionCore::start(const bool visible, const std::function<bool()>& stop) {
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (env_.profileUnlocked && !waitFor(env_.profileUnlocked, env_.lockWaitMs, stop)) {
                if (stop && stop()) return {};
                return QObject::tr("The PHANTOM browser profile is still locked by another instance");
            }
            const QString error = env_.launch(visible);
            if (!error.isEmpty()) return error;
            if (waitFor(env_.cdpAlive, env_.startWaitMs, stop)) {
                if (const QString foreign = foreignPort(); !foreign.isEmpty()) return foreign;
                if (!visible && env_.minimize) env_.minimize();
                return {};
            }
            if (stop && stop()) return {};
            if (attempt == 0 && env_.log) {
                env_.log(QObject::tr("The PHANTOM browser did not open its DevTools port; starting it again."));
            }
        }
        return portError(env_.startWaitMs / 1000);
    }

    QString BrowserSessionCore::showLoginWindow(const std::function<bool()>& stop) {
        // One profile cannot be open twice, so the background instance goes
        // first - and really goes, or the visible one would hand itself to it.
        if (const QString closeError = ensureClosed(); !closeError.isEmpty()) return closeError;
        const QString error = start(true, stop);
        if (error.isEmpty()) loginWindowOpen_ = true;
        return error;
    }

    BrowserSessionCore::Check BrowserSessionCore::checkSession(const ServiceCheck& check) {
        Check result;
        const auto fetch = env_.fetchCookies(check.url);
        if (!fetch.error.isEmpty()) {
            result.problem = QObject::tr("Could not read cookies from the PHANTOM browser: %1").arg(fetch.error);
            return result;
        }
        result.cookies = fetch.cookies;

        const auto built = BrowserSessionHeaders::Build(check.headers, fetch.cookies, check.url, check.auth_origin,
                                                        env_.nowMs() / 1000);
        if (!built.error.isEmpty()) {
            result.state = State::Dead;
            result.problem = NotLoggedInText();
        } else {
            const QByteArray key =
                QCryptographicHash::hash(sapisidOf(fetch.cookies).toUtf8(), QCryptographicHash::Sha1);
            if (validatedAtMs_ >= 0 && env_.nowMs() - validatedAtMs_ < ttlMs() && key == validatedKey_) {
                result.state = State::Alive;
                return result;
            }

            ServiceCheck signedCheck = check;
            signedCheck.browser_session = true;
            signedCheck.session_cookies = fetch.cookies;
            const auto probe = env_.validate(signedCheck);
            if (probe.status == 0) {
                // No answer at all on the direct route. That says nothing about
                // the session; the run's own guard still catches a dead one.
                if (env_.log) {
                    env_.log(QObject::tr("Could not verify the Google session directly (%1); using the browser's "
                                         "cookies %2 as they are.")
                                 .arg(probe.error.isEmpty() ? QObject::tr("no answer") : probe.error,
                                      BrowserSessionHeaders::DescribeCookies(fetch.cookies)));
                }
                result.state = State::Alive;
                return result;
            }
            if (!BrowserSessionHeaders::IsDeadSessionAnswer(probe.status, probe.body)) {
                validatedAtMs_ = env_.nowMs();
                validatedKey_ = key;
                if (env_.log) {
                    env_.log(QObject::tr("Google session from the PHANTOM browser is valid (HTTP %1), cookies %2.")
                                 .arg(probe.status)
                                 .arg(BrowserSessionHeaders::DescribeCookies(fetch.cookies)));
                }
                result.state = State::Alive;
                return result;
            }
            result.state = State::Dead;
            result.problem = QObject::tr("HTTP %1").arg(probe.status);
        }
        validatedAtMs_ = -1;
        if (env_.log) {
            env_.log(QObject::tr("Google session in the PHANTOM browser is not valid (%1); cookies %2.")
                         .arg(result.problem, BrowserSessionHeaders::DescribeCookies(fetch.cookies)));
        }
        return result;
    }

    QString BrowserSessionCore::OpenLoginWindow() {
        {
            std::unique_lock lock(mutex_);
            while (busy_) {
                // Somebody's turn is already waiting on a login window.
                if (loginWindowOpen_) return {};
                changed_.wait_for(lock, std::chrono::milliseconds(100));
            }
            busy_ = true;
        }
        QString error;
        if (!(loginWindowOpen_ && env_.cdpAlive())) {
            validatedAtMs_ = -1;
            error = showLoginWindow({});
        }
        {
            std::lock_guard lock(mutex_);
            busy_ = false; // generation unchanged: this was no acquisition anyone waits on
        }
        changed_.notify_all();
        return error;
    }

    QList<BrowserCookie> BrowserSessionCore::Refresh(const QString& url) {
        if (loginWindowOpen_ || !env_.cdpAlive() || !foreignPort().isEmpty()) return {};
        const auto fetch = env_.fetchCookies(url);
        if (!fetch.error.isEmpty() || sapisidOf(fetch.cookies).isEmpty()) return {};
        return fetch.cookies;
    }

    BrowserSessionCore::Result BrowserSessionCore::Acquire(const ServiceCheck& check,
                                                           const std::function<bool()>& stop, const Mode mode) {
        const bool failFast = mode == Mode::FailFast;
        std::unique_lock lock(mutex_);
        int waitedTicks = 0;
        for (;;) {
            if (!busy_) {
                busy_ = true;
                break;
            }
            // Somebody else is driving the browser: wait for their outcome
            // instead of opening a second login window.
            const quint64 seen = generation_;
            while (busy_ && generation_ == seen) {
                if (stop && stop()) return cancelledResult();
                if (failFast && (loginWindowOpen_ || waitedTicks >= 150)) {
                    return failed(QObject::tr("the Google session is being renewed (a login may be in progress)"));
                }
                changed_.wait_for(lock, std::chrono::milliseconds(100));
                ++waitedTicks;
            }
            // They gave up on a login: so do we, with the same reason. They
            // succeeded, or were cancelled: take our own turn, which after a
            // success costs one cookie read (the proof is still fresh).
            if (generation_ != seen && !last_.ok && !last_.cancelled) return last_;
        }
        lock.unlock();

        Result result = lead(check, stop, mode);

        lock.lock();
        busy_ = false;
        // A fail-fast turn decides nothing for callers who would have waited
        // for a login, so its failure is not handed on to them.
        if (!failFast || result.ok) {
            ++generation_;
            last_ = result;
            last_.cookies.clear(); // waiters fetch their own; nothing to keep around
        }
        changed_.notify_all();
        return result;
    }

    BrowserSessionCore::Result BrowserSessionCore::lead(const ServiceCheck& check, const std::function<bool()>& stop,
                                                        const Mode mode) {
        const bool failFast = mode == Mode::FailFast;
        const auto log = [this](const QString& line) {
            if (env_.log) env_.log(line);
        };
        const auto stopped = [&stop] { return stop && stop(); };

        const qint64 timeoutMs = env_.loginTimeoutMs ? env_.loginTimeoutMs() : qint64(10) * 60 * 1000;
        const qint64 deadline = env_.nowMs() + timeoutMs;
        const int timeoutMin = static_cast<int>((timeoutMs + 59999) / 60000);
        const auto timedOut = [timeoutMin](const QString& problem) {
            if (problem == NotLoggedInText()) {
                return failed(QObject::tr("%1 (no sign-in within %2 min)").arg(problem).arg(timeoutMin));
            }
            return failed(QObject::tr("The Google session in the PHANTOM browser is invalid (%1) and no "
                                      "sign-in happened within %2 min")
                              .arg(problem)
                              .arg(timeoutMin));
        };
        const auto deadNow = [](const QString& problem) {
            return failed(problem == NotLoggedInText()
                              ? problem
                              : QObject::tr("The Google session in the PHANTOM browser is invalid (%1)").arg(problem));
        };

        for (;;) {
            if (stopped()) return cancelledResult();

            if (loginWindowOpen_) {
                if (!env_.cdpAlive()) {
                    loginWindowOpen_ = false;
                    log(QObject::tr("The PHANTOM browser was closed; checking the Google session again."));
                    continue;
                }
                // The window is the user's and stays open. A session that has
                // come alive in it is taken without waiting for it to close.
                const auto state = checkSession(check);
                if (state.state == State::Alive) return alive(state.cookies);
                // The window may be mid-start or mid-navigation; a failed cookie read
                // is no reason to abandon the login. Keep polling.
                if (state.state == State::Error && failFast) return failed(state.problem);
                if (failFast) return deadNow(state.problem);
                if (env_.nowMs() >= deadline) return timedOut(state.problem);
                const qint64 until = qMin(env_.nowMs() + env_.loginPollMs, deadline);
                waitFor([this, until] { return !env_.cdpAlive() || env_.nowMs() >= until; }, INT_MAX, stop);
                continue;
            }

            if (env_.cdpAlive()) {
                // Somebody else's DevTools port is neither read from nor closed.
                if (const QString foreign = foreignPort(); !foreign.isEmpty()) return failed(foreign);
            } else {
                if (const QString closeError = ensureClosed(); !closeError.isEmpty()) return failed(closeError);
                const QString error = start(false, stop);
                if (stopped()) return cancelledResult();
                if (!error.isEmpty()) return failed(error);
            }

            const auto state = checkSession(check);
            if (state.state == State::Alive) return alive(state.cookies);
            if (state.state == State::Error) return failed(state.problem);
            if (failFast) return deadNow(state.problem);
            if (env_.nowMs() >= deadline) return timedOut(state.problem);

            const QString error = showLoginWindow(stop);
            if (stopped()) return cancelledResult();
            if (!error.isEmpty()) return failed(error);
            if (env_.notifyLogin) env_.notifyLogin(LoginPromptText());
        }
    }
} // namespace Configs
