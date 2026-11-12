#pragma once

#include <QString>
#include <QStringList>

namespace Configs {
    // Result of reading a NekoRay / NekoBox `config` folder.
    struct NekoRayImportResult {
        int settingsChanged = 0;
        int routeProfilesAdded = 0;
        // Everything the import chose not to carry across, each with the reason.
        // A migration that silently drops things is one the user cannot trust.
        QStringList notes;
        QString error;

        [[nodiscard]] bool ok() const { return error.isEmpty(); }
    };

    // Imports settings and route profiles from a NekoRay / NekoBox configuration
    // directory - the folder holding `groups/`, `profiles/` and `route_profiles/`.
    //
    // Servers and subscriptions are deliberately not touched: NekoRay stores an
    // outbound as its own `bean` structure, which PHANTOM's parsers do not read,
    // and converting them protocol by protocol is a separate job. Share links
    // exported from NekoRay import through the normal paste path today.
    //
    // The source directory is only ever read.
    NekoRayImportResult ImportNekoRayConfig(const QString& configDir, bool importSettings, bool importRouteProfiles);
} // namespace Configs
