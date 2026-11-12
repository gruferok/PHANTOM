#pragma once

#include <3rdparty/SQLiteCpp/include/SQLiteCpp.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <iostream>
#include <vector>
#include <utility>
#include <type_traits>

#include "include/global/Utils.hpp"

namespace Configs {
    struct ProfileInsertRow {
        int id;
        std::string type;
        std::string name;
        int gid;
        int latency;
        long long latency_at = 0;
        std::string dl_speed;
        std::string ul_speed;
        std::string test_country;
        std::string ip_out;
        std::string outbound_json;
        long long traffic_dl = 0;
        long long traffic_up = 0;
        // v2: pipeline speed floor - numeric rates beside the display strings.
        long long dl_bps = 0;
        long long ul_bps = 0;
    };
    // Bound parameters per profile row, used to size the batch chunks below.
    // Kept as a name rather than a literal because it has to be changed in step
    // with the column list, and it was previously spelled 13 in four places.
    constexpr int PROFILE_ROW_PARAMS = 15;
    // Which logical categories a backup contains / a restore should apply.
    // profiles -> groups, groups_order, profiles tables
    // routes   -> route_profiles, route_rules tables
    // settings -> settings table
    // icons    -> icons/ folder (handled by the UI layer, not the database)
    struct BackupParts {
        bool profiles = false;
        bool routes = false;
        bool settings = false;
        bool icons = false;

        [[nodiscard]] bool anyDb() const { return profiles || routes || settings; }
        [[nodiscard]] bool any() const { return profiles || routes || settings || icons; }
    };

    // Bound-parameter budget for generated statements. The bundled SQLite 3.49 defaults to
    // 32766 variables (older SQLite used 999); 1500 stays conservative and works with either.
    constexpr int BATCH_LIMIT_WRITE = 1500;
    constexpr int BATCH_LIMIT_READ = 4096;
    // Run WAL checkpoint after this many write operations (exec or batch chunk).
    constexpr int WAL_CHECKPOINT_AFTER_WRITES = 10000;

    // How long a statement waits for a competing writer's lock before SQLITE_BUSY
    // is raised. SQLiteCpp defaults to 0, i.e. transient contention fails instantly
    // and surfaces as an exception.
    constexpr int BUSY_TIMEOUT_MS = 5000;

    // Both thresholds must be met; SQLite never returns freed pages to the OS on its own.
    constexpr long long VACUUM_MIN_FREE_BYTES = 4LL * 1024 * 1024; // 4 MiB
    constexpr double VACUUM_MIN_FREE_RATIO = 0.50;                 // 50%

    constexpr int INCREMENTAL_VACUUM_PAGES = 1024;
    constexpr unsigned long MAINTENANCE_DELAY_MS = 30000;

    // Reports a failed statement.
    //
    // Two things this must not do, both learned from crashes rather than from
    // first principles.
    //
    // It must not open one dialog per failure. A modal QMessageBox runs a
    // nested event loop, and that loop dispatches the notifications queued
    // behind it - so a burst of failures opened a dialog inside a dialog inside
    // a dialog until the UI thread ran out of stack. Filing tens of thousands
    // of profiles is a burst like that, and it ended in 0xC00000FD twice. At
    // most one dialog exists at a time now, and it carries the count of the
    // ones it stands in for.
    //
    // And it must not be the only report. Before, a database problem left
    // nothing behind but a window the user had already dismissed: the log knew
    // nothing, so there was no way to find out afterwards what had actually
    // failed. Every failure is written to the log now, deduplicated so that a
    // storm cannot push the rest of the session out of it.
    void NotifyError(const std::string& query, std::exception& e);

    class Database;

    // Every statement handed out by query() holds a read cursor on the one
    // connection until it is destroyed, and a TRUNCATE checkpoint attempted
    // while a cursor is open fails with "database table is locked" - which is
    // exactly the error that kept appearing in the log. Releasing through this
    // deleter is what lets the checkpoint know whether anyone is reading.
    struct StatementReleaser {
        Database* owner = nullptr;
        void operator()(SQLite::Statement* statement) const;
    };

    using StatementPtr = std::unique_ptr<SQLite::Statement, StatementReleaser>;

    class Database {
        SQLite::Database db;
        std::atomic<int> writeCount{0};
        // Statements handed out by query() and not yet destroyed.
        std::atomic<int> openReaders{0};
        // Consecutive checkpoints skipped because of those, so a statement that
        // is never released shows up in the log instead of silently stopping
        // every checkpoint for the rest of the session.
        std::atomic<int> skippedCheckpoints{0};
        // Serialises BEGIN…COMMIT/ROLLBACK on the single connection so two
        // threads cannot interleave transactions (V-P01).
        mutable std::mutex txMutex;
        void maybeCheckpoint(int count);
        void maybeVacuum();

        void execDeleteByIdInChunk(const std::string& table, const std::string& idColumn, const std::vector<int>& ids);
        void execBatchSettingsReplaceChunk(const std::vector<std::pair<std::string, std::string>>& keyValues);
        void execBatchInsertIntPairsChunk(const std::string& table, const std::string& colA, const std::string& colB,
                                         const std::vector<int>& pairs);
        void execBatchInsertProfilesChunk(const std::vector<ProfileInsertRow>& rows);
        void execBatchReplaceProfilesChunk(const std::vector<ProfileInsertRow>& rows);
    public:
        explicit Database(const std::string& path, bool incrementalVacuum = false)
            : db(path, SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE, BUSY_TIMEOUT_MS) {
            // Must precede journal_mode: WAL writes the header, after which auto_vacuum no longer takes.
            if (incrementalVacuum) db.exec("PRAGMA auto_vacuum = INCREMENTAL");
            db.exec("PRAGMA foreign_keys = ON");
            db.exec("PRAGMA journal_mode = WAL");
            db.exec("PRAGMA synchronous = NORMAL");
            db.exec("PRAGMA mmap_size = 67108864"); // 64MB
        }

        // Not safe from the constructor: a VACUUM there stalls startup.
        void RunMaintenance();

    private:

        // 1. Bind one argument; explicit overloads avoid ambiguity on Linux (int32_t/int64_t/uint32_t)
        template<typename T>
        std::enable_if_t<std::is_integral_v<std::decay_t<T>>> bindOne(SQLite::Statement& query, int index, T&& value) {
            query.bind(index, static_cast<int64_t>(value));
        }
        template<typename T>
        std::enable_if_t<std::is_floating_point_v<std::decay_t<T>>> bindOne(SQLite::Statement& query, int index, T&& value) {
            query.bind(index, static_cast<double>(value));
        }
        void bindOne(SQLite::Statement& query, int index, const std::string& value) {
            query.bind(index, value);
        }
        void bindOne(SQLite::Statement& query, int index, const char* value) {
            query.bind(index, value);
        }

        template<typename T, typename... Rest>
        void bindArgs(SQLite::Statement& query, int index, T&& first, Rest&&... rest) {
            bindOne(query, index, std::forward<T>(first));
            bindArgs(query, index + 1, std::forward<Rest>(rest)...);
        }

        void bindArgs(SQLite::Statement& query, int index) {
            // No more args to bind
        }

        // 2. The "PGX Style" Exec (No return value, e.g., UPDATE/INSERT)
        template<typename... Args>
        void exec0(const std::string& sql, Args&&... args) {
            SQLite::Statement query(db, sql);
            bindArgs(query, 1, std::forward<Args>(args)...);
            query.exec();
            maybeCheckpoint(1);
        }

        // Run WAL checkpoint manually (e.g. from a periodic timer). Safe to call from any thread.
        // False when it was skipped or failed, so the caller can keep counting
        // towards the next attempt instead of starting again from zero.
        bool checkpointWal();

        // 3. Helper for fetching a single row
        // Returns a Statement you can extract data from
        template<typename... Args>
        StatementPtr query0(const std::string& sql, Args&&... args) {
            // Counted only once the statement exists: a constructor that threw
            // left nothing behind to release.
            auto* statement = new SQLite::Statement(db, sql);
            openReaders.fetch_add(1);
            StatementPtr query(statement, StatementReleaser{this});
            bindArgs(*query, 1, std::forward<Args>(args)...);
            return query;
        }

        // 4. Execute DELETE FROM table WHERE idColumn IN (ids), chunked by BATCH_LIMIT
        void execDeleteByIdIn0(const std::string& table, const std::string& idColumn, const std::vector<int>& ids) {
            for (size_t off = 0; off < ids.size(); off += BATCH_LIMIT_WRITE) {
                size_t end = std::min(off + BATCH_LIMIT_WRITE, ids.size());
                std::vector<int> chunk(ids.begin() + static_cast<std::ptrdiff_t>(off), ids.begin() + static_cast<std::ptrdiff_t>(end));
                execDeleteByIdInChunk(table, idColumn, chunk);
            }
        }

        // 5. Execute INSERT OR REPLACE INTO settings (key, value) VALUES ..., chunked (2 params per row -> BATCH_LIMIT/2 rows per chunk)
        void execBatchSettingsReplace0(const std::vector<std::pair<std::string, std::string>>& keyValues) {
            const size_t chunkSize = BATCH_LIMIT_WRITE / 2;
            for (size_t off = 0; off < keyValues.size(); off += chunkSize) {
                size_t end = std::min(off + chunkSize, keyValues.size());
                std::vector<std::pair<std::string, std::string>> chunk(keyValues.begin() + static_cast<std::ptrdiff_t>(off),
                                                                       keyValues.begin() + static_cast<std::ptrdiff_t>(end));
                execBatchSettingsReplaceChunk(chunk);
            }
        }

        // 6. Execute INSERT INTO table (colA, colB) VALUES ..., chunked (2 params per pair -> BATCH_LIMIT/2 pairs per chunk)
        void execBatchInsertIntPairs0(const std::string& table, const std::string& colA, const std::string& colB,
                                     const std::vector<int>& pairs) {
            if (pairs.size() < 2 || pairs.size() % 2 != 0) return;
            const size_t chunkPairs = BATCH_LIMIT_WRITE / 2;
            for (size_t off = 0; off < pairs.size() / 2; off += chunkPairs) {
                size_t pairCount = std::min(chunkPairs, pairs.size() / 2 - off);
                std::vector<int> chunk;
                chunk.reserve(pairCount * 2);
                for (size_t i = 0; i < pairCount; ++i) {
                    size_t idx = (off + i) * 2;
                    chunk.push_back(pairs[idx]);
                    chunk.push_back(pairs[idx + 1]);
                }
                execBatchInsertIntPairsChunk(table, colA, colB, chunk);
            }
        }

        // Chunked (PROFILE_ROW_PARAMS params per row -> BATCH_LIMIT/params rows per chunk)
        void execBatchInsertProfiles0(const std::vector<ProfileInsertRow>& rows) {
            const size_t chunkSize = BATCH_LIMIT_WRITE / PROFILE_ROW_PARAMS;
            for (size_t off = 0; off < rows.size(); off += chunkSize) {
                size_t end = std::min(off + chunkSize, rows.size());
                std::vector<ProfileInsertRow> chunk(rows.begin() + static_cast<std::ptrdiff_t>(off),
                                                    rows.begin() + static_cast<std::ptrdiff_t>(end));
                execBatchInsertProfilesChunk(chunk);
            }
        }

        // Same chunking as execBatchInsertProfiles; INSERT OR REPLACE for batch save/update
        void execBatchReplaceProfiles0(const std::vector<ProfileInsertRow>& rows) {
            const size_t chunkSize = BATCH_LIMIT_WRITE / PROFILE_ROW_PARAMS;
            for (size_t off = 0; off < rows.size(); off += chunkSize) {
                size_t end = std::min(off + chunkSize, rows.size());
                std::vector<ProfileInsertRow> chunk(rows.begin() + static_cast<std::ptrdiff_t>(off),
                                                    rows.begin() + static_cast<std::ptrdiff_t>(end));
                execBatchReplaceProfilesChunk(chunk);
            }
        }

    public:
        template<typename... Args>
        void exec(const std::string& sql, Args&&... args) {
            try {
                exec0(sql, std::forward<Args>(args)...);
            } catch (std::exception& e) {
                NotifyError(sql, e);
            }
        }

        // Throwing variant of exec(): lets callers compose an explicit
        // transaction (BEGIN/COMMIT/ROLLBACK) in which a failed statement must
        // abort the whole unit instead of being swallowed per-statement.
        template<typename... Args>
        void execThrow(const std::string& sql, Args&&... args) {
            exec0(sql, std::forward<Args>(args)...);
        }

        template<typename... Args>
        StatementPtr query(const std::string& sql, Args&&... args) {
            try {
                auto query = query0(sql, std::forward<Args>(args)...);
                return query;
            } catch (std::exception& e) {
                NotifyError(sql, e);
                return StatementPtr(nullptr, StatementReleaser{this});
            }
        }

        // Called by StatementReleaser; not meant for anything else.
        void ReleaseReader() { openReaders.fetch_sub(1); }

        void execDeleteByIdIn(const std::string& table, const std::string& idColumn, const std::vector<int>& ids) {
            try {
                execDeleteByIdIn0(table, idColumn, ids);
            } catch (std::exception& e) {
                NotifyError("execDeleteByIdIn for " + table, e);
            }
        }

        void execBatchSettingsReplace(const std::vector<std::pair<std::string, std::string>>& keyValues) {
            try {
                execBatchSettingsReplace0(keyValues);
            } catch (std::exception& e) {
                NotifyError("execBatchSettingsReplace", e);
            }
        }

        void execBatchInsertIntPairs(const std::string& table, const std::string& colA, const std::string& colB,
                                     const std::vector<int>& pairs) {
            try {
                execBatchInsertIntPairs0(table, colA, colB, pairs);
            } catch (std::exception& e) {
                NotifyError("execBatchInsertIntPairs for " + table, e);
            }
        }

        // V-P14: returns false on insert failure so callers can roll back
        // in-memory state (identityMap) instead of silently succeeding.
        bool execBatchInsertProfiles(const std::vector<ProfileInsertRow>& rows) {
            try {
                execBatchInsertProfiles0(rows);
                return true;
            } catch (std::exception& e) {
                NotifyError("execBatchInsertProfiles", e);
                return false;
            }
        }

        bool execBatchReplaceProfiles(const std::vector<ProfileInsertRow>& rows) {
            try {
                execBatchReplaceProfiles0(rows);
                return true;
            } catch (std::exception& e) {
                NotifyError("execBatchReplaceProfiles", e);
                return false;
            }
        }

        // Throws std::exception on failure. Caller must delete destPath if it already exists.
        void backupTo(const std::string& destPath);
        // Throws std::exception on failure.
        void restoreFrom(const std::string& srcPath);

        // Create a snapshot at destPath containing only the selected categories.
        // entity_ids is always retained so restored IDs stay consistent.
        // Caller must delete destPath if it already exists. Throws on failure.
        void backupSelective(const std::string& destPath, const BackupParts& parts);

        // Replace the selected categories in the live database with the contents
        // of the snapshot at srcPath. Only columns present in both schemas are
        // copied, so backups from other versions still restore. Throws on failure.
        void restoreSelective(const std::string& srcPath, const BackupParts& parts);
    };
}
