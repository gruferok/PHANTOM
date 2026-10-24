#pragma once

// v2: subscription blacklist

#include "Database.h"
#include "include/database/entities/Profile.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

#include <memory>
#include <mutex>

namespace Configs {
    // One banned server of one subscription. The identity key is what the ban is
    // actually matched on; everything beside it is there so a person reading the
    // list can tell what they banned and why, and so a key that stopped matching
    // after an upstream change to ExportIdentity can still be recognised by its
    // address.
    struct BlacklistEntry {
        int id = -1;
        int gid = -1;
        QString identity_key;
        QString type;
        QString name;
        QString address;
        QString reason;
        QString source; // manual | pipeline:<plan> | ...
        qint64 added_at = 0;
        QString outbound_json;
    };

    // Per-subscription list of servers a refresh must strike out on arrival.
    //
    // Keyed on the profile's identity (ProfileFilter::IdentityKey) rather than on
    // host:port: identity is already how the program decides "same server, new
    // settings" when a subscription refreshes, so a provider renaming a server
    // does not unblock it, while a genuinely different configuration behind the
    // same front is not blocked by accident.
    class BlacklistRepo {
    private:
        Database& db;
        mutable std::mutex mutex;

        void createTables() const;
        // Reserves `n` consecutive ids in one statement and returns the first.
        [[nodiscard]] int NewEntryIDRange(int n) const;

    public:
        explicit BlacklistRepo(Database& database);

        // Adds every profile that has a server identity to `gid`'s list.
        // Duplicates are dropped by the UNIQUE constraint rather than reported:
        // banning a server twice is not an error. Returns how many rows were
        // actually added.
        //
        // Chains, auto selectors, custom profiles and extra-core profiles are
        // skipped: they have no stable server identity of their own, so a row for
        // one of them could never match anything a refresh brings in.
        int AddBatch(int gid, const QList<std::shared_ptr<Profile>>& profiles, const QString& reason,
                     const QString& source);

        // The same, with a reason per profile (keyed by profile id); `reason` is
        // the fallback for a profile the map does not name. This is what the
        // pipeline uses, so the list shows why each server was rejected rather
        // than one verdict for the whole batch.
        int AddBatch(int gid, const QList<std::shared_ptr<Profile>>& profiles, const QHash<int, QString>& reasons,
                     const QString& reason, const QString& source);

        void Remove(const QList<int>& ids);

        void Clear(int gid);

        [[nodiscard]] QList<BlacklistEntry> List(int gid) const;

        [[nodiscard]] int Count(int gid) const;

        // Just the keys, which is all a refresh needs, and the only form that
        // stays cheap when it is asked for on every update of every group.
        [[nodiscard]] QSet<QString> KeysFor(int gid) const;

        // Called when a group is deleted: the rows are the group's, and SQLite
        // has no foreign key to `groups` here to clean them up.
        void DropGroup(int gid);
    };
} // namespace Configs
