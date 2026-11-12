#include "include/database/PoolSourcesRepo.h"

#include <algorithm>
#include <string>

namespace Configs {
    PoolSourcesRepo::PoolSourcesRepo(Database& database) : db(database) {
        createTables();
    }

    void PoolSourcesRepo::createTables() const {
        db.exec(R"(
            CREATE TABLE IF NOT EXISTS pool_sources (
                id INTEGER PRIMARY KEY,
                name TEXT NOT NULL DEFAULT '',
                kind TEXT NOT NULL DEFAULT 'subscription',
                payload TEXT NOT NULL DEFAULT '',
                enabled INTEGER NOT NULL DEFAULT 1,
                identity_id INTEGER NOT NULL DEFAULT -1,
                last_updated INTEGER NOT NULL DEFAULT 0,
                last_count INTEGER NOT NULL DEFAULT 0,
                last_error TEXT NOT NULL DEFAULT '',
                created_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
                updated_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))
            )
        )");

        // ON DELETE CASCADE is what keeps this table from outliving its
        // profiles: the pool deletes rejected servers outright, and a stale
        // owner row would later hand their id to whichever profile inherits it.
        db.exec(R"(
            CREATE TABLE IF NOT EXISTS pool_members (
                profile_id INTEGER PRIMARY KEY,
                source_id INTEGER NOT NULL DEFAULT -1,
                quarantined_at INTEGER NOT NULL DEFAULT 0,
                FOREIGN KEY(profile_id) REFERENCES profiles(id) ON DELETE CASCADE
            )
        )");

        // Columns added after the table shipped. CREATE TABLE IF NOT EXISTS does
        // nothing for a database that already has the table, so without this a
        // pool set up by an earlier build would answer "no such column" to every
        // read and write of a source - and, worse, would do so once per
        // statement for the whole refresh.
        for (const char* column : {"listed_count", "alive_count", "unique_alive_count", "stats_at"}) {
            if (sourcesColumnExists(column)) continue;
            db.exec(std::string("ALTER TABLE pool_sources ADD COLUMN ") + column +
                    " INTEGER NOT NULL DEFAULT 0");
        }

        // Which sources list which servers. Distinct from pool_members.source_id,
        // which holds one owner - the source that brought a server first - and so
        // cannot answer how much of a source is duplicated elsewhere. Without
        // that, a subscription that carries nothing but other subscriptions'
        // servers looks as valuable as the ones it copies.
        db.exec(R"(
            CREATE TABLE IF NOT EXISTS pool_source_links (
                source_id INTEGER NOT NULL,
                profile_id INTEGER NOT NULL,
                PRIMARY KEY (source_id, profile_id),
                FOREIGN KEY(profile_id) REFERENCES profiles(id) ON DELETE CASCADE
            ) WITHOUT ROWID
        )");
        // The uniqueness question - "how many sources list this server" - is
        // asked per server, which without this index is a scan of the whole
        // table each time.
        db.exec("CREATE INDEX IF NOT EXISTS idx_pool_source_links_profile ON pool_source_links(profile_id)");
    }

    bool PoolSourcesRepo::sourcesColumnExists(const char* columnName) const {
        auto pragma = db.query("PRAGMA table_info(pool_sources)");
        if (!pragma) return false;
        while (pragma->executeStep()) {
            if (pragma->getColumn(1).getString() == columnName) return true;
        }
        return false;
    }

    std::shared_ptr<PoolSource> PoolSourcesRepo::NewSource() {
        return std::make_shared<PoolSource>();
    }

    int PoolSourcesRepo::NewSourceID() const {
        auto query = db.query(
            "UPDATE entity_ids SET pool_source_last_id = pool_source_last_id + 1 RETURNING pool_source_last_id");
        if (query && query->executeStep()) return query->getColumn(0).getInt();
        return 0;
    }

    bool PoolSourcesRepo::AddSource(std::shared_ptr<PoolSource>& source) {
        if (source == nullptr) return false;
        std::lock_guard lock(mutex);
        const int newId = NewSourceID();
        source->id = newId;
        memMap[newId] = source;
        saveToDatabase(source.get(), newId);
        return true;
    }

    void PoolSourcesRepo::saveToDatabase(const PoolSource* source, int id) const {
        db.exec(R"(
            INSERT INTO pool_sources
                (id, name, kind, payload, enabled, identity_id, last_updated, last_count, last_error,
                 listed_count, alive_count, unique_alive_count, stats_at)
            VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
            ON CONFLICT(id) DO UPDATE SET
                name = excluded.name, kind = excluded.kind, payload = excluded.payload,
                enabled = excluded.enabled, identity_id = excluded.identity_id,
                last_updated = excluded.last_updated, last_count = excluded.last_count,
                last_error = excluded.last_error,
                listed_count = excluded.listed_count, alive_count = excluded.alive_count,
                unique_alive_count = excluded.unique_alive_count, stats_at = excluded.stats_at,
                updated_at = strftime('%s', 'now')
        )",
                id,
                source->name.toStdString(),
                SourceKindToString(source->kind).toStdString(),
                source->payload.toStdString(),
                source->enabled ? 1 : 0,
                source->identity_id,
                static_cast<long long>(source->last_updated),
                source->last_count,
                source->last_error.toStdString(),
                source->listed_count,
                source->alive_count,
                source->unique_alive_count,
                static_cast<long long>(source->stats_at));
    }

    std::shared_ptr<PoolSource> PoolSourcesRepo::loadFromDatabase(int id) const {
        auto query = db.query(
            R"(SELECT id, name, kind, payload, enabled, identity_id, last_updated, last_count, last_error,
                      listed_count, alive_count, unique_alive_count, stats_at
               FROM pool_sources WHERE id = ?)",
            id);
        if (!query || !query->executeStep()) return nullptr;

        auto source = std::make_shared<PoolSource>();
        source->id = query->getColumn(0).getInt();
        source->name = QString::fromStdString(query->getColumn(1).getText());
        source->kind = SourceKindFromString(QString::fromStdString(query->getColumn(2).getText()));
        source->payload = QString::fromStdString(query->getColumn(3).getText());
        source->enabled = query->getColumn(4).getInt() != 0;
        source->identity_id = query->getColumn(5).getInt();
        source->last_updated = query->getColumn(6).getInt64();
        source->last_count = query->getColumn(7).getInt();
        source->last_error = QString::fromStdString(query->getColumn(8).getText());
        source->listed_count = query->getColumn(9).getInt();
        source->alive_count = query->getColumn(10).getInt();
        source->unique_alive_count = query->getColumn(11).getInt();
        source->stats_at = query->getColumn(12).getInt64();
        return source;
    }

    std::shared_ptr<PoolSource> PoolSourcesRepo::GetSource(int id) const {
        if (id < 0) return nullptr;
        std::lock_guard lock(mutex);
        if (const auto cached = memMap.find(id); cached != memMap.end()) return cached->second;
        auto source = loadFromDatabase(id);
        if (source != nullptr) memMap[id] = source;
        return source;
    }

    void PoolSourcesRepo::DeleteSource(int id) {
        std::lock_guard lock(mutex);
        memMap.erase(id);
        db.exec("DELETE FROM pool_sources WHERE id = ?", id);
        // The servers themselves are removed by the next refresh, which is the
        // only place that knows the pool group. Orphaning the rows here would
        // leave servers nobody owns and nobody can clean up.
        db.exec("UPDATE pool_members SET source_id = -1 WHERE source_id = ?", id);
    }

    QList<int> PoolSourcesRepo::GetAllSourceIds() const {
        std::lock_guard lock(mutex);
        QList<int> ids;
        auto query = db.query("SELECT id FROM pool_sources ORDER BY id");
        if (!query) return ids;
        while (query->executeStep()) ids.append(query->getColumn(0).getInt());
        return ids;
    }

    bool PoolSourcesRepo::Save(const std::shared_ptr<PoolSource>& source) {
        if (source == nullptr || source->id < 0) return false;
        std::lock_guard lock(mutex);
        memMap[source->id] = source;
        saveToDatabase(source.get(), source->id);
        return true;
    }

    void PoolSourcesRepo::SetOwner(int profileID, int sourceID) const {
        db.exec(R"(
            INSERT INTO pool_members (profile_id, source_id) VALUES (?, ?)
            ON CONFLICT(profile_id) DO UPDATE SET source_id = excluded.source_id
        )",
                profileID, sourceID);
    }

    QHash<int, int> PoolSourcesRepo::Owners() const {
        QHash<int, int> owners;
        auto query = db.query("SELECT profile_id, source_id FROM pool_members");
        if (!query) return owners;
        while (query->executeStep()) {
            owners.insert(query->getColumn(0).getInt(), query->getColumn(1).getInt());
        }
        return owners;
    }

    int PoolSourcesRepo::GetOwner(int profileID) const {
        auto query = db.query("SELECT source_id FROM pool_members WHERE profile_id = ?", profileID);
        if (query && query->executeStep()) return query->getColumn(0).getInt();
        return -1;
    }

    void PoolSourcesRepo::Forget(int profileID) const {
        db.exec("DELETE FROM pool_members WHERE profile_id = ?", profileID);
    }

    void PoolSourcesRepo::MarkQuarantined(int profileID, qint64 when) const {
        db.exec(R"(
            INSERT INTO pool_members (profile_id, quarantined_at) VALUES (?, ?)
            ON CONFLICT(profile_id) DO UPDATE SET quarantined_at = excluded.quarantined_at
        )",
                profileID, static_cast<long long>(when));
    }

    qint64 PoolSourcesRepo::QuarantinedAt(int profileID) const {
        auto query = db.query("SELECT quarantined_at FROM pool_members WHERE profile_id = ?", profileID);
        if (query && query->executeStep()) return query->getColumn(0).getInt64();
        return 0;
    }

    void PoolSourcesRepo::ClearQuarantine(int profileID) const {
        db.exec("UPDATE pool_members SET quarantined_at = 0 WHERE profile_id = ?", profileID);
    }

    namespace {
        // Rows per statement. Every value written here is an integer the program
        // produced itself - a profile id, a source id, a unix time - so they are
        // written into the statement rather than bound, the same way
        // execDeleteByIdIn already builds its id list. That is what allows a
        // run-length list to be written at all: the bound-parameter helpers take
        // their arguments as a compile-time pack.
        constexpr int kRowsPerStatement = 500;

        template<typename Emit>
        void inChunks(const int total, const Emit& emit) {
            for (int start = 0; start < total; start += kRowsPerStatement) {
                emit(start, std::min(start + kRowsPerStatement, total));
            }
        }
    } // namespace

    void PoolSourcesRepo::SetOwnerBatch(const QList<QPair<int, int>>& profileAndSource) const {
        inChunks(static_cast<int>(profileAndSource.size()), [&](const int from, const int to) {
            std::string sql = "INSERT INTO pool_members (profile_id, source_id) VALUES ";
            for (int i = from; i < to; ++i) {
                if (i > from) sql += ",";
                sql += "(" + std::to_string(profileAndSource[i].first) + "," +
                       std::to_string(profileAndSource[i].second) + ")";
            }
            sql += " ON CONFLICT(profile_id) DO UPDATE SET source_id = excluded.source_id";
            db.exec(sql);
        });
    }

    void PoolSourcesRepo::MarkQuarantinedBatch(const QList<int>& profileIDs, const qint64 when) const {
        const std::string stamp = std::to_string(static_cast<long long>(when));
        inChunks(static_cast<int>(profileIDs.size()), [&](const int from, const int to) {
            std::string sql = "INSERT INTO pool_members (profile_id, quarantined_at) VALUES ";
            for (int i = from; i < to; ++i) {
                if (i > from) sql += ",";
                sql += "(" + std::to_string(profileIDs[i]) + "," + stamp + ")";
            }
            sql += " ON CONFLICT(profile_id) DO UPDATE SET quarantined_at = excluded.quarantined_at";
            db.exec(sql);
        });
    }

    void PoolSourcesRepo::ClearQuarantineBatch(const QList<int>& profileIDs) const {
        inChunks(static_cast<int>(profileIDs.size()), [&](const int from, const int to) {
            std::string sql = "UPDATE pool_members SET quarantined_at = 0 WHERE profile_id IN (";
            for (int i = from; i < to; ++i) {
                if (i > from) sql += ",";
                sql += std::to_string(profileIDs[i]);
            }
            sql += ")";
            db.exec(sql);
        });
    }

    void PoolSourcesRepo::ReplaceListings(const int sourceID, const QList<int>& profileIDs) const {
        db.exec("DELETE FROM pool_source_links WHERE source_id = " + std::to_string(sourceID));
        const std::string source = std::to_string(sourceID);
        inChunks(static_cast<int>(profileIDs.size()), [&](const int from, const int to) {
            std::string sql = "INSERT OR IGNORE INTO pool_source_links (source_id, profile_id) VALUES ";
            for (int i = from; i < to; ++i) {
                if (i > from) sql += ",";
                sql += "(" + source + "," + std::to_string(profileIDs[i]) + ")";
            }
            db.exec(sql);
        });
    }

    void PoolSourcesRepo::ForgetListingsOfMissingSources(const QList<int>& existingSourceIDs) const {
        std::string sql = "DELETE FROM pool_source_links";
        if (!existingSourceIDs.isEmpty()) {
            sql += " WHERE source_id NOT IN (";
            for (int i = 0; i < existingSourceIDs.size(); ++i) {
                if (i > 0) sql += ",";
                sql += std::to_string(existingSourceIDs[i]);
            }
            sql += ")";
        }
        db.exec(sql);
    }

    QHash<int, int> PoolSourcesRepo::ListedCounts() const {
        QHash<int, int> counts;
        auto query = db.query("SELECT source_id, COUNT(*) FROM pool_source_links GROUP BY source_id");
        if (!query) return counts;
        while (query->executeStep()) counts.insert(query->getColumn(0).getInt(), query->getColumn(1).getInt());
        return counts;
    }

    void PoolSourcesRepo::AliveCounts(const int aliveGroupID, QHash<int, int>& alive,
                                      QHash<int, int>& uniqueAlive) const {
        alive.clear();
        uniqueAlive.clear();
        if (aliveGroupID < 0) return;

        // One pass, two answers. The window function counts how many sources
        // list each server without a correlated subquery per row, which on a
        // listing table of a few hundred thousand rows is the difference between
        // a query and a stall.
        auto query = db.query(R"(
            WITH live AS (
                SELECT l.source_id AS source_id,
                       l.profile_id AS profile_id,
                       COUNT(*) OVER (PARTITION BY l.profile_id) AS listers
                FROM pool_source_links l
                JOIN profiles p ON p.id = l.profile_id
                WHERE p.gid = ?
            )
            SELECT source_id, COUNT(*), SUM(CASE WHEN listers = 1 THEN 1 ELSE 0 END)
            FROM live GROUP BY source_id
        )",
                              aliveGroupID);
        if (!query) return;
        while (query->executeStep()) {
            const int sourceID = query->getColumn(0).getInt();
            alive.insert(sourceID, query->getColumn(1).getInt());
            uniqueAlive.insert(sourceID, query->getColumn(2).getInt());
        }
    }

    QHash<int, qint64> PoolSourcesRepo::QuarantineStamps() const {
        QHash<int, qint64> stamps;
        auto query = db.query("SELECT profile_id, quarantined_at FROM pool_members WHERE quarantined_at != 0");
        if (!query) return stamps;
        while (query->executeStep()) {
            stamps.insert(query->getColumn(0).getInt(), query->getColumn(1).getInt64());
        }
        return stamps;
    }
} // namespace Configs
