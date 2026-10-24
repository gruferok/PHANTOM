#pragma once

#include <QByteArray>
#include <QList>
#include <QPair>
#include <QString>

namespace Configs {
    // How one identity field resolves against the application-wide defaults.
    //
    // Three states rather than two, because an empty string cannot express the
    // difference between "the panel should see no such header at all" and "the
    // panel should see this header carrying an empty value" - and for panels
    // that fingerprint clients, that difference decides whether a subscription
    // updates or gets refused.
    enum class FieldMode : int {
        Inherit = 0, // use the global setting
        Omit = 1,    // send nothing for this field
        Custom = 2   // send `value`
    };

    struct IdentityField {
        FieldMode mode = FieldMode::Inherit;
        QString value;
    };

    using HeaderPair = QPair<QString, QString>;

    // What a subscription request actually carries once an identity has been
    // resolved against the global settings and this machine's real details.
    struct ResolvedIdentity {
        QString userAgent; // empty means "leave the default alone"
        QList<QPair<QByteArray, QByteArray>> headers;
        QList<HeaderPair> urlParams;
    };

    // The device details an identity falls back to when a field says Inherit.
    struct IdentityDefaults {
        QString userAgent;
        QString hwid;
        QString os;
        QString osVersion;
        QString model;
        bool sendDeviceHeaders = false;
    };

    // A per-subscription client persona: what a panel sees when PHANTOM fetches
    // the subscription. Panels that restrict which client may fetch look at the
    // User-Agent and the device headers, so both are addressable per group
    // rather than once per application.
    class SubIdentity {
    public:
        int id = -1;
        QString name;
        QString preset; // empty for hand-made identities

        IdentityField user_agent;
        IdentityField hwid;
        IdentityField os;
        IdentityField os_version;
        IdentityField model;

        QList<HeaderPair> extra_headers;
        QList<HeaderPair> url_params;

        SubIdentity() = default;

        // Folds this identity over `defaults` into the concrete headers of one
        // request. Values are sanitised here rather than at entry, so a value
        // that was legal when typed cannot become an injection later.
        [[nodiscard]] ResolvedIdentity Resolve(const IdentityDefaults& defaults) const;

        // The resolution used when a group names no identity at all: global
        // settings only, so existing setups keep behaving exactly as before.
        [[nodiscard]] static ResolvedIdentity ResolveDefaults(const IdentityDefaults& defaults);

        // Rejects CR/LF and over-long values. A header value carrying a newline
        // splits the request into two, so this is a correctness guard, not a
        // tidiness one. Returns false when `value` cannot be sent safely.
        [[nodiscard]] static bool IsSafeHeaderValue(const QString& value);

        [[nodiscard]] static bool IsSafeHeaderName(const QString& name);

        // Longest value we will put in a header. Chosen well above any real
        // HWID or User-Agent and well below the point where a server rejects
        // the request outright.
        static constexpr int kMaxValueLength = 1000;
    };
} // namespace Configs
