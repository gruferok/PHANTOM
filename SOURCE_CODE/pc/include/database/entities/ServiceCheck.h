#pragma once

#include "include/database/entities/SubIdentity.h" // HeaderPair

#include <QList>
#include <QString>

namespace Configs {
    // What a probe concluded about one outbound.
    namespace Verdict {
        // These strings cross the RPC boundary to the core and back, so they are
        // part of the contract with core/server/test_utils/service_test_utils.go.
        inline constexpr auto Ok = "ok";
        inline constexpr auto RegionBlocked = "region_blocked";
        inline constexpr auto Unreachable = "unreachable";
        inline constexpr auto Unknown = "unknown";
    } // namespace Verdict

    namespace RuleMatch {
        inline constexpr auto BodyContains = "body_contains";
        inline constexpr auto StatusEquals = "status_equals";
        inline constexpr auto HeaderContains = "header_contains";
    } // namespace RuleMatch

    // One cookie as the local browser reported it over DevTools. The value is
    // a live credential: it is never logged, only names and counts are.
    struct BrowserCookie {
        QString name;
        QString value;
        QString domain;
    };

    // One clause of a check: where to look, what to look for, what it proves.
    struct CheckRule {
        QString match;   // one of RuleMatch
        QString value;
        QString header;  // only read by RuleMatch::HeaderContains
        QString verdict; // one of Verdict
    };

    // A reachability-and-region probe against one service. Rules live in data
    // rather than in code because providers reword their errors far more often
    // than we ship releases - a broken check is then a five-second edit instead
    // of a rebuild.
    class ServiceCheck {
    public:
        int id = -1;
        QString name;
        // Shipped with PHANTOM. Built-ins may be copied and edited but not
        // deleted, so an upgrade cannot resurrect what a user removed.
        bool builtin = false;

        QString url;
        QString method = "GET";
        QList<HeaderPair> headers;
        QList<CheckRule> rules;

        // Verdict when the request completed but no rule matched. Deliberately
        // Unknown rather than Ok: a probe that recognised nothing has proved
        // nothing, and treating that as success would quietly keep servers the
        // check was meant to catch.
        QString default_verdict = Verdict::Unknown;

        int timeout_ms = 8000;

        // Request body, sent as typed for methods that take one. Empty means no
        // body. An RPC endpoint expecting a JSON payload answers a bodyless POST
        // with a parse error rather than with the verdict being asked for.
        QString body;

        // A Google browser session, for the endpoints that refuse API keys.
        //
        // Some of Google's own backends - the one behind AI Studio among them -
        // answer "API keys are not supported by this API, expected OAuth2" and
        // evaluate the region only once a principal is established. There is no
        // public OAuth client for them, so the only credential that reaches that
        // check is the one a browser already holds: the SAPISID cookie, which
        // the browser proves possession of by signing each request.
        //
        // Empty means the check sends no session at all, which is what every
        // ordinary check wants.
        QString auth_sapisid;
        // What the signature is bound to. Must match the Origin the request
        // carries, because the origin is part of what gets hashed.
        QString auth_origin;

        // Take the session from PHANTOM's own browser instead of from pasted
        // Cookie/SAPISID values. Cookies copied by hand die within about half
        // an hour (Google rotates them), while the browser keeps them fresh;
        // BrowserSession reads them over DevTools right before each use.
        bool browser_session = false;

        // Not stored. Filled by BrowserSession::Resolve for the one run that
        // asked for it; when set, ResolvedHeaders() signs with these instead of
        // the stored Cookie/Authorization/X-Goog-AuthUser.
        QList<BrowserCookie> session_cookies;

        ServiceCheck() = default;

        // `headers`, plus the session signature when a SAPISID is set.
        //
        // Computed per call rather than stored: the timestamp is part of what is
        // signed, so a signature kept in the headers list goes stale and the
        // check starts failing for a reason that looks nothing like the cause.
        [[nodiscard]] QList<HeaderPair> ResolvedHeaders() const;

        // Applies the rules to one response, first match wins, and reports which
        // rule decided it. Used only by the editor's "test now" preview: real
        // runs are judged inside the core, where the request actually leaves
        // through the outbound being measured.
        //
        // This mirrors ruleMatches() in
        // core/server/test_utils/service_test_utils.go. The two are small and
        // must stay identical - a preview that disagrees with the real verdict
        // is worse than no preview.
        [[nodiscard]] QString Evaluate(int status, const QString& body,
                                       const QList<HeaderPair>& responseHeaders,
                                       QString* matchedRule = nullptr) const;
    };
} // namespace Configs
