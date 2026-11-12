#include "include/database/Database.h"
#include <3rdparty/SQLiteCpp/include/Backup.h>
#include <set>

#include "include/global/Logger.hpp"

#include <QDateTime>
#include <QHash>
#include <QMutex>
#include <QObject>

namespace Configs {
    namespace {
        // Guards the single dialog. Set before the notification is queued and
        // cleared when the dialog closes, so nothing can open a second one from
        // inside the first - which is the nesting that used to end the process.
        std::atomic<bool> dialogOpen{false};
        // Failures that happened while a dialog was up or during the quiet
        // period after one; reported as a count by the next dialog.
        std::atomic<int> undisplayed{0};
        std::atomic<qint64> lastDialogClosedMs{0};

        // How long after a dialog closes the next one is held back. A database
        // that is failing fails for a while, and a user who has read the
        // message once does not need it again every few milliseconds.
        constexpr qint64 kQuietMs = 30000;

        // Log volume control. A failure that repeats tens of thousands of times
        // carries no more information the tenth time than the third, and left
        // unchecked it rotates the rest of the session out of the log - which
        // is the very evidence this function exists to preserve.
        constexpr int kVerbatimRepeats = 3;
        constexpr int kSummariseEvery = 1000;

        QMutex seenMutex;
        QHash<QString, int> seenCounts;
    } // namespace

    void NotifyError(const std::string& query, std::exception& e) {
        const QString shortQuery = QString::fromStdString(query.substr(0, 200));
        const QString what = QString::fromUtf8(e.what());

        // Keyed on the message alone: the same fault reached through twenty
        // different statements is one fault, and it is the message that says
        // which.
        int seen = 0;
        {
            QMutexLocker lock(&seenMutex);
            seen = ++seenCounts[what];
        }
        if (seen <= kVerbatimRepeats) {
            LOG_ERROR(QStringLiteral("[db] statement failed: %1 | %2").arg(what, shortQuery));
        } else if (seen % kSummariseEvery == 0) {
            LOG_ERROR(QStringLiteral("[db] same failure %1 times now: %2").arg(seen).arg(what));
        }

        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - lastDialogClosedMs.load() < kQuietMs) {
            undisplayed.fetch_add(1);
            return;
        }
        bool expected = false;
        if (!dialogOpen.compare_exchange_strong(expected, true)) {
            undisplayed.fetch_add(1);
            return;
        }

        runOnUiThread([shortQuery, what] {
            const int hidden = undisplayed.exchange(0);
            QString text = QObject::tr("Failed for %1 with exception: %2\nyour database may be corrupted")
                               .arg(shortQuery, what);
            if (hidden > 0) {
                text += QStringLiteral("\n\n") +
                        QObject::tr("%n further database error(s) went to the log instead of to a window.",
                                    "", hidden);
            }
            MessageBoxWarning(QObject::tr("DB error occurred"), text);
            lastDialogClosedMs.store(QDateTime::currentMSecsSinceEpoch());
            dialogOpen.store(false);
        });
    }

    void StatementReleaser::operator()(SQLite::Statement* statement) const {
        delete statement;
        if (owner != nullptr) owner->ReleaseReader();
    }

    void Database::maybeCheckpoint(int count) {
        if (writeCount.fetch_add(count) >= WAL_CHECKPOINT_AFTER_WRITES) {
            // V-P02: сбрасываем счётчик независимо от того, удался ли чекпоинт.
            // Иначе при открытых читателях каждый subsequent write будет
            // хаммеровать checkpointWal() с той же ошибкой "database table is
            // locked", и чекпоинт никогда не дождётся своего шанса.
            const bool checkpointed = checkpointWal();
            if (!checkpointed) {
                LOG_WARN(QStringLiteral("[db] WAL checkpoint skipped at write threshold; retrying next cycle"));
            }
            writeCount = 0;
        }
    }

    // How many attempts in a row may be skipped before the log says so. A
    // statement that is never destroyed would otherwise stop every checkpoint
    // for the rest of the session without a word.
    constexpr int CHECKPOINT_SKIPS_BEFORE_WARNING = 50;

    bool Database::checkpointWal() {
        // The checkpoint runs on the same connection as everything else, so an
        // open cursor anywhere in the program makes it fail with "database table
        // is locked". Nothing is lost by waiting: the writes are already in the
        // WAL, and the next write attempts it again.
        if (const int readers = openReaders.load(); readers > 0) {
            if (skippedCheckpoints.fetch_add(1) + 1 >= CHECKPOINT_SKIPS_BEFORE_WARNING) {
                skippedCheckpoints = 0;
                LOG_WARN(QStringLiteral("[db] WAL checkpoint kept waiting for %1 open query(s)").arg(readers));
            }
            return false;
        }
        skippedCheckpoints = 0;
        try {
            db.exec("PRAGMA wal_checkpoint(TRUNCATE)");
        } catch (std::exception& e) {
            LOG_ERROR(QStringLiteral("[db] WAL checkpoint failed: %1").arg(QString::fromUtf8(e.what())));
            return false;
        }
        return true;
    }

    void Database::RunMaintenance() {
        checkpointWal();
        maybeVacuum();
    }

    void Database::maybeVacuum() {
        try {
            const long long freePages = db.execAndGet("PRAGMA freelist_count").getInt64();
            const long long pageCount = db.execAndGet("PRAGMA page_count").getInt64();
            const long long pageSize  = db.execAndGet("PRAGMA page_size").getInt64();
            if (pageCount <= 0 || pageSize <= 0 || freePages <= 0) return;

            const long long freeBytes = freePages * pageSize;
            const double freeRatio = static_cast<double>(freePages) / static_cast<double>(pageCount);
            if (freeBytes < VACUUM_MIN_FREE_BYTES || freeRatio < VACUUM_MIN_FREE_RATIO) return;

            if (db.execAndGet("PRAGMA auto_vacuum").getInt64() == 2) {
                db.exec("PRAGMA incremental_vacuum(" + std::to_string(INCREMENTAL_VACUUM_PAGES) + ")");
            } else {
                db.exec("VACUUM");
            }
            // In WAL mode the on-disk shrink only lands once the WAL is checkpointed.
            checkpointWal();
        } catch (std::exception& e) {
            // A concurrent transaction on this connection fails VACUUM; next launch retries.
            LOG_ERROR(QStringLiteral("[db] vacuum check failed: %1").arg(QString::fromUtf8(e.what())));
        }
    }

    void Database::execDeleteByIdInChunk(const std::string& table, const std::string& idColumn, const std::vector<int>& ids) {
        if (ids.empty()) return;
        std::string sql = "DELETE FROM " + table + " WHERE " + idColumn + " IN (";
        for (size_t i = 0; i < ids.size(); ++i) {
            if (i > 0) sql += ",";
            sql += std::to_string(ids[i]);
        }
        sql += ")";
        try {
            db.exec(sql);
            maybeCheckpoint(ids.size());
        } catch (std::exception& e) {
            LOG_ERROR(QStringLiteral("[db] batch delete from %1 failed; %2 rows stay: %3").arg(QString::fromStdString(table)).arg(static_cast<int>(ids.size())).arg(QString::fromUtf8(e.what())));
        }
    }

    void Database::execBatchSettingsReplaceChunk(const std::vector<std::pair<std::string, std::string>>& keyValues) {
        if (keyValues.empty()) return;
        std::string sql = "INSERT OR REPLACE INTO settings (key, value) VALUES ";
        for (size_t i = 0; i < keyValues.size(); ++i) {
            if (i > 0) sql += ",";
            sql += "(?,?)";
        }
        try {
            SQLite::Statement stmt(db, sql);
            for (size_t i = 0; i < keyValues.size(); ++i) {
                stmt.bind(static_cast<int>(2 * i + 1), keyValues[i].first);
                stmt.bind(static_cast<int>(2 * i + 2), keyValues[i].second);
            }
            stmt.exec();
            maybeCheckpoint(1);
        } catch (std::exception& e) {
            LOG_ERROR(QStringLiteral("[db] batch settings write failed; %1 values were not saved: %2").arg(static_cast<int>(keyValues.size())).arg(QString::fromUtf8(e.what())));
        }
    }

    void Database::execBatchInsertIntPairsChunk(const std::string& table, const std::string& colA, const std::string& colB,
                                                 const std::vector<int>& pairs) {
        if (pairs.size() < 2 || pairs.size() % 2 != 0) return;
        std::string sql = "INSERT INTO " + table + " (" + colA + "," + colB + ") VALUES ";
        const size_t n = pairs.size() / 2;
        for (size_t i = 0; i < n; ++i) {
            if (i > 0) sql += ",";
            sql += "(?,?)";
        }
        try {
            SQLite::Statement stmt(db, sql);
            for (size_t i = 0; i < pairs.size(); ++i) {
                stmt.bind(static_cast<int>(i + 1), pairs[i]);
            }
            stmt.exec();
            maybeCheckpoint(pairs.size() / 2);
        } catch (std::exception& e) {
            LOG_ERROR(QStringLiteral("[db] batch insert into %1 failed; %2 rows were not written: %3").arg(QString::fromStdString(table)).arg(static_cast<int>(pairs.size() / 2)).arg(QString::fromUtf8(e.what())));
        }
    }

    void Database::execBatchInsertProfilesChunk(const std::vector<ProfileInsertRow>& rows) {
        if (rows.empty()) return;
        const size_t n = rows.size();
        std::string sql = "INSERT INTO profiles (id, type, name, gid, latency, latency_at, dl_speed, ul_speed, test_country, ip_out, outbound_json, traffic_dl, traffic_up, dl_bps, ul_bps) VALUES ";
        for (size_t i = 0; i < n; ++i) {
            if (i > 0) sql += ",";
            sql += "(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)";
        }
        SQLite::Statement stmt(db, sql);
        int idx = 1;
        for (const auto& r : rows) {
            stmt.bind(idx++, r.id);
            stmt.bind(idx++, r.type);
            stmt.bind(idx++, r.name);
            stmt.bind(idx++, r.gid);
            stmt.bind(idx++, r.latency);
            stmt.bind(idx++, static_cast<int64_t>(r.latency_at));
            stmt.bind(idx++, r.dl_speed);
            stmt.bind(idx++, r.ul_speed);
            stmt.bind(idx++, r.test_country);
            stmt.bind(idx++, r.ip_out);
            stmt.bind(idx++, r.outbound_json);
            stmt.bind(idx++, static_cast<int64_t>(r.traffic_dl));
            stmt.bind(idx++, static_cast<int64_t>(r.traffic_up));
            // v2: pipeline speed floor
            stmt.bind(idx++, static_cast<int64_t>(r.dl_bps));
            stmt.bind(idx++, static_cast<int64_t>(r.ul_bps));
        }
        stmt.exec();
        maybeCheckpoint(static_cast<int>(rows.size()));
    }

    void Database::execBatchReplaceProfilesChunk(const std::vector<ProfileInsertRow>& rows) {
        if (rows.empty()) return;
        const size_t n = rows.size();
        std::string sql = "INSERT OR REPLACE INTO profiles (id, type, name, gid, latency, latency_at, dl_speed, ul_speed, test_country, ip_out, outbound_json, traffic_dl, traffic_up, dl_bps, ul_bps) VALUES ";
        for (size_t i = 0; i < n; ++i) {
            if (i > 0) sql += ",";
            sql += "(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)";
        }
        SQLite::Statement stmt(db, sql);
        int idx = 1;
        for (const auto& r : rows) {
            stmt.bind(idx++, r.id);
            stmt.bind(idx++, r.type);
            stmt.bind(idx++, r.name);
            stmt.bind(idx++, r.gid);
            stmt.bind(idx++, r.latency);
            stmt.bind(idx++, static_cast<int64_t>(r.latency_at));
            stmt.bind(idx++, r.dl_speed);
            stmt.bind(idx++, r.ul_speed);
            stmt.bind(idx++, r.test_country);
            stmt.bind(idx++, r.ip_out);
            stmt.bind(idx++, r.outbound_json);
            stmt.bind(idx++, static_cast<int64_t>(r.traffic_dl));
            stmt.bind(idx++, static_cast<int64_t>(r.traffic_up));
            // v2: pipeline speed floor
            stmt.bind(idx++, static_cast<int64_t>(r.dl_bps));
            stmt.bind(idx++, static_cast<int64_t>(r.ul_bps));
        }
        stmt.exec();
        maybeCheckpoint(static_cast<int>(rows.size()));
    }

    void Database::backupTo(const std::string& destPath) {
        SQLite::Database destDb(destPath, SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
        SQLite::Backup backup(destDb, db);
        backup.executeStep(-1);
    }

    void Database::restoreFrom(const std::string& srcPath) {
        SQLite::Database srcDb(srcPath, SQLite::OPEN_READONLY);
        SQLite::Backup restore(db, srcDb);
        restore.executeStep(-1);
    }

    namespace {
        // Tables that make up each logical category. Delete order matters when
        // foreign keys are on; we copy with them off, but keep child-first order
        // for clarity and so re-enabling FK checks afterwards stays consistent.
        const std::vector<std::string> kProfileTables = {"profiles", "groups_order", "groups"};
        const std::vector<std::string> kRouteTables = {"route_rules", "route_profiles"};
        const std::vector<std::string> kSettingsTables = {"settings"};
        // group_blacklist holds per-subscription bans including outbound_json,
        // which carries the full server configuration. A selective backup must
        // never leak it into another subscription's snapshot.
        const std::vector<std::string> kBlacklistTables = {"group_blacklist"};

        std::vector<std::string> tableColumns(SQLite::Database& d, const std::string& schema, const std::string& table) {
            std::vector<std::string> cols;
            // schema/table are internal constants, not user input -> safe to inline.
            SQLite::Statement q(d, "PRAGMA " + schema + ".table_info(" + table + ")");
            while (q.executeStep()) cols.emplace_back(q.getColumn(1).getText());
            return cols;
        }

        bool tableExists(SQLite::Database& d, const std::string& schema, const std::string& table) {
            SQLite::Statement q(d, "SELECT 1 FROM " + schema + ".sqlite_master WHERE type='table' AND name=?");
            q.bind(1, table);
            return q.executeStep();
        }

        // Replace every row of main.<table> with the rows from bak.<table>,
        // copying only the columns that exist in both schemas.
        void copyTable(SQLite::Database& d, const std::string& table) {
            if (!tableExists(d, "main", table) || !tableExists(d, "bak", table)) return;

            const auto mainCols = tableColumns(d, "main", table);
            const auto bakColsVec = tableColumns(d, "bak", table);
            const std::set<std::string> bakCols(bakColsVec.begin(), bakColsVec.end());

            std::string colList;
            for (const auto& c : mainCols) {
                if (bakCols.count(c) == 0) continue;
                if (!colList.empty()) colList += ",";
                colList += "\"" + c + "\"";
            }
            if (colList.empty()) return;

            d.exec("DELETE FROM main." + table);
            d.exec("INSERT INTO main." + table + " (" + colList + ") SELECT " + colList + " FROM bak." + table);
        }
    }

    void Database::backupSelective(const std::string& destPath, const BackupParts& parts) {
        // Take a full, WAL-safe snapshot first (same mechanism as backupTo),
        // then strip the categories the user did not select. entity_ids is
        // always kept so profile/route IDs stay consistent on restore.
        {
            SQLite::Database destDb(destPath, SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
            SQLite::Backup backup(destDb, db);
            backup.executeStep(-1);
        }

        SQLite::Database dest(destPath, SQLite::OPEN_READWRITE);
        auto wipe = [&](const std::vector<std::string>& tables) {
            for (const auto& t : tables) {
                try {
                    if (tableExists(dest, "main", t)) dest.exec("DELETE FROM " + t);
                } catch (...) {}
            }
        };
        if (!parts.profiles) wipe(kProfileTables);
        if (!parts.routes) wipe(kRouteTables);
        if (!parts.settings) wipe(kSettingsTables);
        // group_blacklist is always stripped from a selective backup: its
        // outbound_json carries full server configs that must not be exported
        // alongside a profile/route/settings subset.
        wipe(kBlacklistTables);
        try { dest.exec("VACUUM"); } catch (...) {}
    }

    void Database::restoreSelective(const std::string& srcPath, const BackupParts& parts) {
        if (!parts.anyDb()) return;

        std::lock_guard<std::mutex> lock(txMutex);

        {
            SQLite::Statement attach(db, "ATTACH DATABASE ? AS bak");
            attach.bind(1, srcPath);
            attach.exec();
        }

        try {
            // foreign_keys must be toggled outside a transaction to take effect.
            db.exec("PRAGMA foreign_keys = OFF");
            db.exec("BEGIN IMMEDIATE");

            if (parts.profiles) for (const auto& t : kProfileTables) copyTable(db, t);
            if (parts.routes) for (const auto& t : kRouteTables) copyTable(db, t);
            if (parts.settings) for (const auto& t : kSettingsTables) copyTable(db, t);

            // Keep the ID counters ahead of any restored data so freshly created
            // profiles/groups/routes never collide with restored ones.
            if (parts.profiles || parts.routes) {
                const bool bakIds = tableExists(db, "bak", "entity_ids");
                db.exec(
                    "UPDATE entity_ids SET "
                    "profile_last_id = MAX(profile_last_id,"
                    "(SELECT COALESCE(MAX(id),0) FROM profiles)" +
                    std::string(bakIds ? ",(SELECT COALESCE(MAX(profile_last_id),0) FROM bak.entity_ids)" : "") + "),"
                    "group_last_id = MAX(group_last_id,"
                    "(SELECT COALESCE(MAX(id),0) FROM groups)" +
                    std::string(bakIds ? ",(SELECT COALESCE(MAX(group_last_id),0) FROM bak.entity_ids)" : "") + "),"
                    "route_profile_last_id = MAX(route_profile_last_id,"
                    "(SELECT COALESCE(MAX(id),0) FROM route_profiles)" +
                    std::string(bakIds ? ",(SELECT COALESCE(MAX(route_profile_last_id),0) FROM bak.entity_ids)" : "") + ")");
            }

            db.exec("COMMIT");
        } catch (...) {
            try { db.exec("ROLLBACK"); } catch (...) {}
            try { db.exec("PRAGMA foreign_keys = ON"); } catch (...) {}
            try { db.exec("DETACH DATABASE bak"); } catch (...) {}
            throw;
        }

        db.exec("PRAGMA foreign_keys = ON");
        db.exec("DETACH DATABASE bak");
        checkpointWal();
    }
}
