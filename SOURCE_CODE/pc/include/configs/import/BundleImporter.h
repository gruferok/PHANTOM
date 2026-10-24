#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

// The phone-to-PC direction of the bundle (DOCUMENTATION/BUNDLE_SPEC_V1.md).
//
// Until now the format only ever went one way: the desktop wrote it, the phone
// read it. LAN sync needs the other direction — a phone (or another desktop)
// pushes its configuration here — so this is the reader. The phone's own importer
// (`mobile/sub/.../BundleImporter.kt`) is the model it follows, deliberately:
// both sides then merge the same way, and a sync in either direction produces the
// same result.
//
// What it does, and what it refuses to do:
//   - merges by identity rather than replacing: a subscription is matched by URL,
//     a route profile and a check by name, an identity by name. A match is
//     updated in place; everything else is added. Nothing is ever deleted, and a
//     second sync of the same bundle changes nothing.
//   - leaves test results alone. A bundle carries configuration, not measurements,
//     and a ping recorded on a phone says nothing about this machine's route to
//     that server.
//   - has one transaction boundary per record, not one for the whole bundle: a
//     single malformed route rule then costs that rule, not the import.

namespace Configs::Import {
    struct BundleReport {
        bool ok = true;
        QString error;

        int identitiesAdded = 0;
        int subscriptionsAdded = 0;
        int subscriptionsUpdated = 0;
        int serversAdded = 0;
        int serversAlreadyThere = 0;
        int routesAdded = 0;
        int routesUpdated = 0;
        int checksAdded = 0;
        int checksUpdated = 0;
        int rulesSkipped = 0;
        bool activeRouteChanged = false;

        // Human-readable notes: what could not travel (a rule matching an app
        // package, an outbound naming a server that is not in the bundle), and
        // what was left alone. Meant for the dialog, not for parsing.
        QStringList warnings;

        [[nodiscard]] QString Summary() const;
    };

    // Reads one bundle and merges it into this database. Safe to call from any
    // thread that already talks to the repositories, i.e. the UI thread.
    BundleReport ImportBundle(const QJsonObject& bundle);
}
