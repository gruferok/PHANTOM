#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>

#include "include/database/entities/Group.h"
#include "include/database/entities/RouteProfile.h"
#include "include/database/entities/ServiceCheck.h"
#include "include/database/entities/SubIdentity.h"

// "Export to phone": the bundle PHANTOM Mobile imports. Format:
// docs/mobile/bundle-v1.md, example: docs/mobile/fixtures/bundle-v1.json.
namespace Configs::Export {
    struct MobileBundleOptions {
        QList<int> groupIds;
        QList<int> routeProfileIds;
        QList<int> checkIds;
        int activeRouteId = -1;
    };

    struct MobileBundleResult {
        QJsonObject bundle;
        // One line per thing that did not make it into the bundle, for the
        // export report. Rules also appear in their profile's own `skipped`.
        QStringList skipped;
    };

    // A profile a route rule sends traffic to, as far as the bundle cares:
    // its type decides whether it can travel at all, and the link is how it
    // travels. An empty link means it cannot be expressed as a share link.
    struct RuleServer {
        QString type;
        QString name;
        QString link;
    };

    // Pure: everything comes in through the arguments, so the tests need no
    // database. `serverById` returns nullopt for a profile that no longer
    // exists. Groups that are not subscriptions (no URL), archived groups and
    // the pool group are never exported, whatever the caller passes.
    MobileBundleResult BuildMobileBundle(const QList<std::shared_ptr<Group>>& groups,
                                         const std::function<std::shared_ptr<SubIdentity>(int)>& identityById,
                                         const IdentityDefaults& defaults, bool sendDeviceHeaders,
                                         const QList<std::shared_ptr<RouteProfile>>& routes,
                                         const std::function<std::optional<RuleServer>(int)>& serverById,
                                         const QList<ServiceCheck>& checks, int activeRouteId,
                                         int poolGroupId = -1);

    // RFC 1952 gzip of `data`. qCompress yields a zlib stream; the phone wants
    // gzip, so the deflate body is rewrapped with a gzip header and trailer.
    QByteArray Gzip(const QByteArray& data);

    // phantom://bundle/<base64url(gzip(compact JSON))>, without padding.
    QString EncodeDeepLink(const QJsonObject& bundle);

    // Longest link "Copy link" will put on the clipboard; past this the
    // dialog asks for a file instead.
    inline constexpr qsizetype kMaxDeepLinkLength = 64 * 1024;
} // namespace Configs::Export
