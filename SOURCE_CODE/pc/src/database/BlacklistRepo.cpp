// v2: subscription blacklist

#include "include/database/BlacklistRepo.h"

#include <algorithm>
#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <string>

namespace Configs {
    namespace {
        // Types with no server identity of their own. A chain is several servers,
        // an auto selector is whichever member answers, a custom full config and
        // an extra-core profile are not addressed by host and port at all - so a
        // row for any of them could never match a server a refresh brings in, and
        // banning one would only look as though it had worked.
        //
        // Every `custom` profile is excluded, not only the full-config kind the
        // design names: a custom outbound with a `server` field could in principle
        // be keyed, but the identity of a hand-written JSON blob is the blob, and a
        // subscription does not deliver those. A deliberate simplification.
        bool hasServerIdentity(const std::shared_ptr<Profile>& profile) {
            if (profile == nullptr || profile->outbound == nullptr) return false;
            const auto& type = profile->type;
            if (type == "chain" || type == "autoselector" || type == "custom" || type == "extracore") {
                return false;
            }
            return !profile->outbound->server.isEmpty();
        }

        // Rows per statement, as elsewhere: a run of a pool-sized group can hand
        // this thousands of servers at once, and a statement each would be a
        // transaction and a WAL write each.
        constexpr int kRowsPerStatement = 200;

        // Escapes one value into a SQL string literal, over the UTF-8 bytes rather
        // than the QChars: a profile name in this fork can be thousands of
        // characters long (the pool has one of 3.8k), and per-character QString
        // conversion would allocate once per character of every row in the batch.
        // No UTF-8 continuation byte can be 0x27, so scanning bytes for the quote
        // is exact.
        std::string quoted(const QString& value) {
            const QByteArray utf8 = value.toUtf8();
            std::string out;
            out.reserve(static_cast<size_t>(utf8.size()) + 2);
            out += '\'';
            for (const char ch : utf8) {
                if (ch == '\'') out += "''";
                else out += ch;
            }
            out += '\'';
            return out;
        }
    } // namespace

    BlacklistRepo::BlacklistRepo(Database& database) : db(database) {
        createTables();
    }

    void BlacklistRepo::createTables() const {
        db.exec(R"(
            CREATE TABLE IF NOT EXISTS group_blacklist (
                id INTEGER PRIMARY KEY,
                gid INTEGER NOT NULL,
                identity_key TEXT NOT NULL,
                type TEXT NOT NULL DEFAULT '',
                name TEXT NOT NULL DEFAULT '',
                address TEXT NOT NULL DEFAULT '',
                reason TEXT NOT NULL DEFAULT '',
                source TEXT NOT NULL DEFAULT '',
                added_at INTEGER NOT NULL DEFAULT (strftime('%s','now')),
                outbound_json TEXT NOT NULL DEFAULT '',
                UNIQUE(gid, identity_key)
            )
        )");
        auto pragma = db.query("PRAGMA table_info(group_blacklist)");
        bool hasOutboundJson = false;
        if (pragma) {
            while (pragma->executeStep()) {
                if (pragma->getColumn(1).getString() == "outbound_json") {
                    hasOutboundJson = true;
                    break;
                }
            }
        }
        if (!hasOutboundJson) {
            db.exec("ALTER TABLE group_blacklist ADD COLUMN outbound_json TEXT NOT NULL DEFAULT ''");
        }
        // Every read is "what does this group ban", so without the index each one
        // scans the whole table - and one of them happens on every refresh of
        // every subscription.
        db.exec("CREATE INDEX IF NOT EXISTS group_blacklist_gid ON group_blacklist(gid)");
    }

    int BlacklistRepo::NewEntryIDRange(const int n) const {
        if (n <= 0) return 0;
        // As ProfilesRepo::NewProfileIDRange: RETURNING gives the new counter
        // (old + n), so the first id of the range is that minus n plus one.
        auto query = db.query(
            "UPDATE entity_ids SET blacklist_last_id = blacklist_last_id + ? RETURNING blacklist_last_id", n);
        if (query && query->executeStep()) return query->getColumn(0).getInt() - n + 1;
        return 0;
    }

    int BlacklistRepo::AddBatch(const int gid, const QList<std::shared_ptr<Profile>>& profiles,
                                const QString& reason, const QString& source) {
        return AddBatch(gid, profiles, {}, reason, source);
    }

    int BlacklistRepo::AddBatch(const int gid, const QList<std::shared_ptr<Profile>>& profiles,
                                const QHash<int, QString>& reasons, const QString& reason, const QString& source) {
        if (gid < 0 || profiles.isEmpty()) return 0;

        std::lock_guard lock(mutex);
        const auto before = [this, gid] {
            auto query = db.query("SELECT COUNT(*) FROM group_blacklist WHERE gid = ?", gid);
            if (query && query->executeStep()) return query->getColumn(0).getInt();
            return 0;
        }();

        // Built as literals rather than bound: a bound-parameter pack cannot be
        // assembled at runtime for a row count only known here. Strings go
        // through `quoted`, which is the only escaping this file does.
        QList<std::shared_ptr<Profile>> eligible;
        eligible.reserve(profiles.size());
        for (const auto& profile : profiles) {
            if (hasServerIdentity(profile)) eligible.append(profile);
        }
        if (eligible.isEmpty()) return 0;

        // One id reservation for the whole batch rather than one per row: the
        // ids are only unique handles, and this is the batch-statement rule the
        // rest of the file keeps.
        int nextID = NewEntryIDRange(static_cast<int>(eligible.size()));
        if (nextID <= 0) return 0;

        const std::string reasonSql = quoted(reason);
        const std::string sourceSql = quoted(source);
        for (int offset = 0; offset < eligible.size(); offset += kRowsPerStatement) {
            const int end = std::min<int>(offset + kRowsPerStatement, static_cast<int>(eligible.size()));
            std::string sql =
                "INSERT OR IGNORE INTO group_blacklist (id, gid, identity_key, type, name, address, reason, source, outbound_json) VALUES ";
            bool first = true;
            for (int i = offset; i < end; ++i) {
                const auto& profile = eligible[i];
                const auto key = ProfileFilter::IdentityKey(profile);
                if (key.isEmpty()) continue;
                if (!first) sql += ",";
                first = false;
                // The profile's own reason when the caller has one, the batch's
                // otherwise. A row per VALUES tuple was always the shape here, so
                // a reason per row costs nothing.
                const auto own = reasons.constFind(profile->id);
                const std::string rowReason =
                    own != reasons.constEnd() && !own->isEmpty() ? quoted(*own) : reasonSql;
                QString jsonStr;
                if (profile->outbound) {
                    jsonStr = QString::fromUtf8(QJsonDocument(profile->outbound->ExportToJson()).toJson(QJsonDocument::Compact));
                }
                sql += "(" + std::to_string(nextID++) + "," + std::to_string(gid) + "," + quoted(key) + "," +
                       quoted(profile->type) + "," + quoted(profile->outbound->name) + "," +
                       quoted(profile->outbound->DisplayAddress()) + "," + rowReason + "," + sourceSql + "," +
                       quoted(jsonStr) + ")";
            }
            if (first) continue;
            db.exec(sql);
        }

        auto after = db.query("SELECT COUNT(*) FROM group_blacklist WHERE gid = ?", gid);
        const int now = after && after->executeStep() ? after->getColumn(0).getInt() : before;
        return std::max(0, now - before);
    }

    void BlacklistRepo::Remove(const QList<int>& ids) {
        if (ids.isEmpty()) return;
        std::lock_guard lock(mutex);
        db.execDeleteByIdIn("group_blacklist", "id", std::vector<int>(ids.begin(), ids.end()));
    }

    void BlacklistRepo::Clear(const int gid) {
        if (gid < 0) return;
        std::lock_guard lock(mutex);
        db.exec("DELETE FROM group_blacklist WHERE gid = ?", gid);
    }

    QList<BlacklistEntry> BlacklistRepo::List(const int gid) const {
        QList<BlacklistEntry> entries;
        if (gid < 0) return entries;
        std::lock_guard lock(mutex);
        auto query = db.query(
            R"(SELECT id, gid, identity_key, type, name, address, reason, source, added_at, outbound_json
               FROM group_blacklist WHERE gid = ? ORDER BY added_at DESC, id DESC)",
            gid);
        if (!query) return entries;
        while (query->executeStep()) {
            BlacklistEntry entry;
            entry.id = query->getColumn(0).getInt();
            entry.gid = query->getColumn(1).getInt();
            entry.identity_key = QString::fromStdString(query->getColumn(2).getText());
            entry.type = QString::fromStdString(query->getColumn(3).getText());
            entry.name = QString::fromStdString(query->getColumn(4).getText());
            entry.address = QString::fromStdString(query->getColumn(5).getText());
            entry.reason = QString::fromStdString(query->getColumn(6).getText());
            entry.source = QString::fromStdString(query->getColumn(7).getText());
            entry.added_at = query->getColumn(8).getInt64();
            entry.outbound_json = QString::fromStdString(query->getColumn(9).getText());
            entries.append(entry);
        }
        return entries;
    }

    int BlacklistRepo::Count(const int gid) const {
        if (gid < 0) return 0;
        std::lock_guard lock(mutex);
        auto query = db.query("SELECT COUNT(*) FROM group_blacklist WHERE gid = ?", gid);
        if (query && query->executeStep()) return query->getColumn(0).getInt();
        return 0;
    }

    QSet<QString> BlacklistRepo::KeysFor(const int gid) const {
        QSet<QString> keys;
        if (gid < 0) return keys;
        std::lock_guard lock(mutex);
        auto query = db.query("SELECT identity_key FROM group_blacklist WHERE gid = ?", gid);
        if (!query) return keys;
        while (query->executeStep()) {
            keys.insert(QString::fromStdString(query->getColumn(0).getText()));
        }
        return keys;
    }

    void BlacklistRepo::DropGroup(const int gid) {
        Clear(gid);
    }
} // namespace Configs
