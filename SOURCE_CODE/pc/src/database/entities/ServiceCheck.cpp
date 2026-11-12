#include "include/database/entities/ServiceCheck.h"

#include "include/testing/BrowserSessionCore.h"

#include <QCryptographicHash>
#include <QDateTime>

namespace Configs {
    namespace {
        bool hasHeader(const QList<HeaderPair>& headers, const QString& name) {
            for (const auto& [key, value] : headers) {
                if (key.compare(name, Qt::CaseInsensitive) == 0) return true;
            }
            return false;
        }

        QString headerValue(const QList<HeaderPair>& headers, const QString& name) {
            for (const auto& [key, value] : headers) {
                if (key.compare(name, Qt::CaseInsensitive) == 0) return value;
            }
            return {};
        }

        bool ruleMatches(const CheckRule& rule, int status, const QString& body,
                         const QList<HeaderPair>& headers) {
            if (rule.match == RuleMatch::BodyContains) {
                return !rule.value.isEmpty() && body.contains(rule.value);
            }
            if (rule.match == RuleMatch::StatusEquals) {
                bool parsed = false;
                const int want = rule.value.toInt(&parsed);
                return parsed && status == want;
            }
            if (rule.match == RuleMatch::HeaderContains) {
                if (rule.header.isEmpty() || rule.value.isEmpty()) return false;
                return headerValue(headers, rule.header).contains(rule.value);
            }
            return false;
        }
    } // namespace

    QList<HeaderPair> ServiceCheck::ResolvedHeaders() const {
        // Sanitised here rather than at each sender, so the preview and the real
        // run agree. A value is trimmed and then required to be free of CR and
        // LF: a Cookie copied out of devtools very often arrives with a trailing
        // newline, and a header carrying one is either split by the transport or
        // dropped by it - the second of which shows up as "no credentials" for a
        // check that is, as far as its owner can see, filled in.
        //
        // Deliberately not SubIdentity::IsSafeHeaderValue: that caps a value at
        // a thousand characters, and a Google session cookie is comfortably
        // longer than that.
        QList<HeaderPair> resolved;
        resolved.reserve(headers.size());
        for (const auto& [name, value] : headers) {
            const QString cleanName = name.trimmed();
            const QString cleanValue = value.trimmed();
            if (!SubIdentity::IsSafeHeaderName(cleanName)) continue;
            if (cleanValue.contains(QLatin1Char('\n')) || cleanValue.contains(QLatin1Char('\r'))) continue;
            resolved.append({cleanName, cleanValue});
        }
        // A session read from the browser replaces the stored one, and is
        // signed afresh on every call, like the stored SAPISID below.
        if (browser_session && !session_cookies.isEmpty()) {
            const auto built = BrowserSessionHeaders::Build(resolved, session_cookies, url, auth_origin,
                                                            QDateTime::currentSecsSinceEpoch());
            if (built.error.isEmpty()) return built.headers;
        }
        if (auth_sapisid.isEmpty()) return resolved;

        // Google's web clients do not carry a bearer token to these endpoints.
        // They sign each request with the cookie they already hold: the header
        // is a timestamp and the SHA-1 of "<timestamp> <SAPISID> <origin>", and
        // the server recomputes it from the cookie it received. Nothing secret
        // is sent that the Cookie header did not already carry.
        const QString origin =
            auth_origin.isEmpty() ? QStringLiteral("https://aistudio.google.com") : auth_origin;
        const auto stamp = QString::number(QDateTime::currentSecsSinceEpoch());
        const QString material = QStringLiteral("%1 %2 %3").arg(stamp, auth_sapisid, origin);
        const auto digest =
            QString::fromUtf8(QCryptographicHash::hash(material.toUtf8(), QCryptographicHash::Sha1).toHex());

        // All three flavours, as a browser sends them. They are nominally
        // derived from three different cookies - SAPISID, __Secure-1PAPISID and
        // __Secure-3PAPISID - but those hold the same value, so the three
        // digests come out identical; a captured request confirmed it. One field
        // is therefore enough, and a server that only accepts one of the three
        // still finds the one it wants.
        const QString signature = QStringLiteral("SAPISIDHASH %1_%2 SAPISID1PHASH %1_%2 SAPISID3PHASH %1_%2")
                                      .arg(stamp, digest);

        // A hand-written Authorization wins, and that is the escape hatch when
        // a service wants a shape this does not produce: paste the header
        // straight out of the browser's own request. It expires with the
        // timestamp inside it, which is exactly why computing one is the
        // default.
        if (!hasHeader(resolved, QStringLiteral("Authorization"))) {
            resolved.append({QStringLiteral("Authorization"), signature});
        }
        // The origin is part of what was signed, so it has to travel with the
        // signature or the server hashes something else and rejects it.
        if (!hasHeader(resolved, QStringLiteral("Origin"))) {
            resolved.append({QStringLiteral("Origin"), origin});
        }
        return resolved;
    }

    QString ServiceCheck::Evaluate(int status, const QString& body,
                                   const QList<HeaderPair>& responseHeaders,
                                   QString* matchedRule) const {
        for (const auto& rule : rules) {
            if (!ruleMatches(rule, status, body, responseHeaders)) continue;
            if (matchedRule != nullptr) *matchedRule = rule.match + ":" + rule.value;
            return rule.verdict;
        }
        if (matchedRule != nullptr) matchedRule->clear();
        return default_verdict.isEmpty() ? QString(Verdict::Unknown) : default_verdict;
    }
} // namespace Configs
