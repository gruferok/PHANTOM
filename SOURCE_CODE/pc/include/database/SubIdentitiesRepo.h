#pragma once

#include "Database.h"
#include "include/database/entities/SubIdentity.h"

#include <QList>
#include <QString>
#include <map>
#include <memory>
#include <mutex>

namespace Configs {
    // Stores the per-subscription client personas. Kept in its own table rather
    // than as columns on `groups` because one persona is normally shared by
    // several subscriptions, and copies of a persona drift apart.
    class SubIdentitiesRepo {
    private:
        Database& db;
        mutable std::mutex mutex;
        mutable std::map<int, std::shared_ptr<SubIdentity>> memMap;

        void createTables() const;
        void seedPresets();
        void saveToDatabase(const SubIdentity* identity, int id) const;
        std::shared_ptr<SubIdentity> loadFromDatabase(int id) const;
        int NewIdentityID() const;

    public:
        explicit SubIdentitiesRepo(Database& database);

        [[nodiscard]] static std::shared_ptr<SubIdentity> NewIdentity();

        bool AddIdentity(std::shared_ptr<SubIdentity>& identity);

        std::shared_ptr<SubIdentity> GetIdentity(int id) const;

        void DeleteIdentity(int id);

        [[nodiscard]] QList<int> GetAllIdentityIds() const;

        bool Save(const std::shared_ptr<SubIdentity>& identity);

        // The personas shipped with PHANTOM, mirroring what the popular clients
        // actually send. Panels that filter by client match on these, so the
        // list is data and stays editable: a client changes its User-Agent far
        // more often than we ship a release.
        struct Preset {
            const char* key;
            const char* name;
            const char* userAgent;
        };
        [[nodiscard]] static QList<Preset> Presets();

        // Fabricates a plausible, stable identifier of the requested shape.
        // `shape` is one of "guid", "android", "imei".
        [[nodiscard]] static QString GenerateHwid(const QString& shape);
    };
} // namespace Configs
