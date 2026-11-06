#include "include/database/ProfilesRepo.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSet>
#include <map>
#include <string>

#include "include/database/GroupsRepo.h"
#include "include/configs/common/OutboundFactory.h"
#include "include/ui/mainwindow.h"


namespace Configs {
    ProfilesRepo::ProfilesRepo(Database& database) : db(database) {
        createTables();
    }

    void ProfilesRepo::createTables() const {
        // Note: This table has a foreign key to groups(id).
        // Ensure GroupsRepo::createTables() is called before this method
        // to avoid foreign key constraint errors.
        // Create profiles table
        db.exec(R"(
            CREATE TABLE IF NOT EXISTS profiles (
                id INTEGER PRIMARY KEY,
                type TEXT NOT NULL,
                name TEXT,
                gid INTEGER NOT NULL DEFAULT 0,
                latency INTEGER NOT NULL DEFAULT 0,
                dl_speed TEXT,
                ul_speed TEXT,
                test_country TEXT,
                ip_out TEXT,
                outbound_json TEXT NOT NULL,
                traffic_dl INTEGER NOT NULL DEFAULT 0,
                traffic_up INTEGER NOT NULL DEFAULT 0,
                created_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
                updated_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
                FOREIGN KEY(gid) REFERENCES groups(id) ON DELETE CASCADE
            )
        )");

        // When the latency in the row was measured. Lets a consumer decide
        // whether a stored result is still worth trusting instead of guessing.
        if (!profilesColumnExists("latency_at"))
            db.exec("ALTER TABLE profiles ADD COLUMN latency_at INTEGER NOT NULL DEFAULT 0");

        // v2: pipeline speed floor. Numeric throughput beside the display
        // strings; 0 means "never measured", which is also what the migration
        // leaves on every existing row, so the speed stage passes them through
        // rather than condemning a database it has never tested.
        for (const char* column : {"dl_bps", "ul_bps"}) {
            if (profilesColumnExists(column)) continue;
            db.exec(std::string("ALTER TABLE profiles ADD COLUMN ") + column +
                    " INTEGER NOT NULL DEFAULT 0");
        }

        db.exec("CREATE INDEX IF NOT EXISTS idx_profiles_name ON profiles(name)");

        // One durable outcome per profile and pipeline stage. Keeping this
        // separate from profiles leaves the hot batch-insert format unchanged
        // and makes manual profile deletion clean up its markers by cascade.
        db.exec(R"(
            CREATE TABLE IF NOT EXISTS profile_test_markers (
                profile_id INTEGER NOT NULL,
                stage_id TEXT NOT NULL,
                passed INTEGER NOT NULL,
                measured_at INTEGER NOT NULL DEFAULT 0,
                reason TEXT NOT NULL DEFAULT '',
                latency_ms INTEGER NOT NULL DEFAULT -1,
                dl_bps INTEGER NOT NULL DEFAULT -1,
                ul_bps INTEGER NOT NULL DEFAULT -1,
                PRIMARY KEY(profile_id, stage_id),
                FOREIGN KEY(profile_id) REFERENCES profiles(id) ON DELETE CASCADE
            )
        )");
        db.exec("CREATE INDEX IF NOT EXISTS idx_profile_test_markers_stage "
                "ON profile_test_markers(stage_id, passed)");
    }

    bool ProfilesRepo::profilesColumnExists(const char* columnName) const {
        auto pragma = db.query("PRAGMA table_info(profiles)");
        if (!pragma) return false;
        while (pragma->executeStep()) {
            if (pragma->getColumn(1).getText() == std::string(columnName)) return true;
        }
        return false;
    }

    std::shared_ptr<Profile> ProfilesRepo::profileFromJson(const QJsonObject& json) const {
        auto profile = std::make_shared<Profile>();
        
        // Simple fields
        profile->type = json["type"].toString();
        profile->name = json["name"].toString();
        profile->id = json["id"].toInt();
        profile->gid = json["gid"].toInt();
        profile->latency = json["latency"].toInt();
        profile->latency_at = json["latency_at"].toVariant().toLongLong();
        profile->dl_speed = json["dl_speed"].toString();
        profile->ul_speed = json["ul_speed"].toString();
        profile->test_country = json["test_country"].toString();
        profile->ip_out = json["ip_out"].toString();
        
        // Reconstruct outbound (bean is not needed in new implementation)
        QString type = profile->type;
        if (type == "hysteria2") {
            type = "hysteria";
        }

        Configs::outbound* outbound = Configs::NewOutboundByType(type);

        profile->outbound = std::shared_ptr<Configs::outbound>(outbound);
        
        // Parse complex objects from JSON
        if (json.contains("outbound") && json["outbound"].isObject()) {
            profile->outbound->ParseFromJson(json["outbound"].toObject());
        }
        
        if (json.contains("traffic_dl")) profile->traffic_downlink = json["traffic_dl"].toVariant().toLongLong();
        if (json.contains("traffic_up")) profile->traffic_uplink = json["traffic_up"].toVariant().toLongLong();
        // v2: pipeline speed floor
        profile->dl_bps = json["dl_bps"].toVariant().toLongLong();
        profile->ul_bps = json["ul_bps"].toVariant().toLongLong();
        
        profile->name = profile->outbound->name;
        
        return profile;
    }

    void ProfilesRepo::saveToDatabase(const Profile* profile, int id) const {
        QString outboundJson;
        if (profile->outbound) {
            QJsonDocument outboundDoc(profile->outbound->ExportToJson());
            outboundJson = QString::fromUtf8(outboundDoc.toJson(QJsonDocument::Compact));
        }
        QString name = profile->outbound ? profile->outbound->name : QString();

        db.exec(R"(
            INSERT INTO profiles
            (id, type, name, gid, latency, latency_at, dl_speed, ul_speed, test_country,
            ip_out, outbound_json, traffic_dl, traffic_up, dl_bps, ul_bps)
            VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
            ON CONFLICT(id) DO UPDATE SET
                type = excluded.type, name = excluded.name, gid = excluded.gid,
                latency = excluded.latency, latency_at = excluded.latency_at,
                dl_speed = excluded.dl_speed, ul_speed = excluded.ul_speed,
                test_country = excluded.test_country, ip_out = excluded.ip_out,
                outbound_json = excluded.outbound_json,
                traffic_dl = excluded.traffic_dl, traffic_up = excluded.traffic_up,
                dl_bps = excluded.dl_bps, ul_bps = excluded.ul_bps,
                updated_at = strftime('%s', 'now')
        )",
            id,
            profile->type.toStdString(),
            name.toStdString(),
            profile->gid,
            profile->latency,
            static_cast<long long>(profile->latency_at),
            profile->dl_speed.toStdString(),
            profile->ul_speed.toStdString(),
            profile->test_country.toStdString(),
            profile->ip_out.toStdString(),
            outboundJson.toStdString(),
            static_cast<long long>(profile->traffic_downlink),
            static_cast<long long>(profile->traffic_uplink),
            // v2: pipeline speed floor
            static_cast<long long>(profile->dl_bps),
            static_cast<long long>(profile->ul_bps)
        );
    }

    ProfileInsertRow ProfilesRepo::profileToInsertRow(const Profile* profile, int id, int gid) const {
        QString outboundJson;
        if (profile->outbound) {
            outboundJson = QString::fromUtf8(QJsonDocument(profile->outbound->ExportToJson()).toJson(QJsonDocument::Compact));
        }
        QString name = profile->outbound ? profile->outbound->name : QString();
        ProfileInsertRow row;
        row.id = id;
        row.type = profile->type.toStdString();
        row.name = name.toStdString();
        row.gid = gid;
        row.latency = profile->latency;
        row.latency_at = static_cast<long long>(profile->latency_at);
        row.dl_speed = profile->dl_speed.toStdString();
        row.ul_speed = profile->ul_speed.toStdString();
        row.test_country = profile->test_country.toStdString();
        row.ip_out = profile->ip_out.toStdString();
        row.outbound_json = outboundJson.toStdString();
        row.traffic_dl = static_cast<long long>(profile->traffic_downlink);
        row.traffic_up = static_cast<long long>(profile->traffic_uplink);
        // v2: pipeline speed floor
        row.dl_bps = static_cast<long long>(profile->dl_bps);
        row.ul_bps = static_cast<long long>(profile->ul_bps);
        return row;
    }

    std::shared_ptr<Profile> ProfilesRepo::profileFromRow(SQLite::Statement& stmt) const {
        QJsonObject json;
        json["id"] = stmt.getColumn(0).getInt();
        json["type"] = QString::fromStdString(stmt.getColumn(1).getText());
        json["name"] = QString::fromStdString(stmt.getColumn(2).getText());
        json["gid"] = stmt.getColumn(3).getInt();
        json["latency"] = stmt.getColumn(4).getInt();
        json["latency_at"] = static_cast<qint64>(stmt.getColumn(5).getInt64());
        json["dl_speed"] = QString::fromStdString(stmt.getColumn(6).getText());
        json["ul_speed"] = QString::fromStdString(stmt.getColumn(7).getText());
        json["test_country"] = QString::fromStdString(stmt.getColumn(8).getText());
        json["ip_out"] = QString::fromStdString(stmt.getColumn(9).getText());

        QString outboundJsonStr = QString::fromStdString(stmt.getColumn(10).getText());
        QJsonDocument outboundDoc = QJsonDocument::fromJson(outboundJsonStr.toUtf8());
        if (!outboundDoc.isNull() && outboundDoc.isObject()) {
            json["outbound"] = outboundDoc.object();
        }

        json["traffic_dl"] = static_cast<qint64>(stmt.getColumn(11).getInt64());
        json["traffic_up"] = static_cast<qint64>(stmt.getColumn(12).getInt64());
        // v2: pipeline speed floor
        json["dl_bps"] = static_cast<qint64>(stmt.getColumn(13).getInt64());
        json["ul_bps"] = static_cast<qint64>(stmt.getColumn(14).getInt64());
        
        return profileFromJson(json);
    }

    void ProfilesRepo::loadTestMarkers(const QList<std::shared_ptr<Profile>>& profiles) const {
        QHash<int, std::shared_ptr<Profile>> byID;
        QList<int> ids;
        for (const auto& profile : profiles) {
            if (profile == nullptr || profile->id < 0) continue;
            byID.insert(profile->id, profile);
            ids.append(profile->id);
        }

        for (int off = 0; off < ids.size(); off += Configs::BATCH_LIMIT_READ) {
            const int end = std::min(off + Configs::BATCH_LIMIT_READ, static_cast<int>(ids.size()));
            const auto chunk = ids.sliced(off, end - off);
            QString idList;
            for (const int id : chunk) {
                if (!idList.isEmpty()) idList += QStringLiteral(",");
                idList += QString::number(id);
            }
            if (idList.isEmpty()) continue;
            auto query = db.query(
                "SELECT profile_id, stage_id, passed, measured_at, reason, latency_ms, dl_bps, ul_bps "
                "FROM profile_test_markers WHERE profile_id IN (" + idList.toStdString() + ")");
            if (!query) continue;
            while (query->executeStep()) {
                const auto profile = byID.value(query->getColumn(0).getInt());
                if (profile == nullptr) continue;
                ProfileTestMarker marker;
                marker.stage_id = QString::fromStdString(query->getColumn(1).getText());
                marker.passed = query->getColumn(2).getInt() != 0;
                marker.measured_at = static_cast<qint64>(query->getColumn(3).getInt64());
                marker.reason = QString::fromStdString(query->getColumn(4).getText());
                marker.latency_ms = static_cast<qint64>(query->getColumn(5).getInt64());
                marker.dl_bps = static_cast<qint64>(query->getColumn(6).getInt64());
                marker.ul_bps = static_cast<qint64>(query->getColumn(7).getInt64());
                profile->SetTestMarker(marker);
            }
        }
    }

    std::shared_ptr<Profile> ProfilesRepo::loadFromDatabase(int id) const {
        auto query = db.query(R"(
            SELECT id, type, name, gid, latency, latency_at, dl_speed, ul_speed, test_country,
                   ip_out, outbound_json, traffic_dl, traffic_up, dl_bps, ul_bps
            FROM profiles WHERE id = ?
        )", id);
        if (!query || !query->executeStep()) {
            return nullptr;
        }
        auto profile = profileFromRow(*query);
        loadTestMarkers({profile});
        return profile;
    }

    std::shared_ptr<Profile> ProfilesRepo::NewProfile(const QString &type) {
        Configs::outbound* outbound = Configs::NewOutboundByType(type);

        // Bean is legacy, pass nullptr
        return std::make_shared<Profile>(outbound, type);
    }

    bool ProfilesRepo::AddProfile(std::shared_ptr<Profile>& profile, int gid) {
        if (profile->id >= 0) return false;
        int newId = NewProfileID();
        profile->id = newId;
        profile->gid = gid < 0 ? Configs::dataManager->settingsRepo->current_group : gid;
        QMutexLocker locker(&mutex);
        identityMap[newId] = std::weak_ptr<Profile>(profile);
        saveToDatabase(profile.get(), profile->id);
        if (auto group = dataManager->groupsRepo->GetGroup(profile->gid)) {
            group->AddProfile(profile->id);
            dataManager->groupsRepo->Save(group);
        } else {
            return false;
        }
        return true;
    }

    bool ProfilesRepo::AddProfileBatch(QList<std::shared_ptr<Profile>>& profiles, int gid) {
        gid = gid < 0 ? Configs::dataManager->settingsRepo->current_group : gid;
        auto group = dataManager->groupsRepo->GetGroup(gid);
        if (!group) return false;

        QList<std::shared_ptr<Profile>> toAdd;
        for (auto& profile : profiles) {
            if (profile->id < 0) toAdd.append(profile);
        }
        if (toAdd.isEmpty()) return true;

        int n = toAdd.size();
        int firstId = NewProfileIDRange(n);

        QMutexLocker locker(&mutex);

        // Assign IDs and build rows, but do NOT touch identityMap yet —
        // V-P14: identityMap is updated only after a successful DB insert,
        // so a failed insert never leaves phantom entries in the map.
        std::vector<ProfileInsertRow> rows;
        rows.reserve(n);
        for (int i = 0; i < n; ++i) {
            int id = firstId + i;
            toAdd[i]->id = id;
            toAdd[i]->gid = gid;
            rows.push_back(profileToInsertRow(toAdd[i].get(), toAdd[i]->id, toAdd[i]->gid));
        }

        if (!db.execBatchInsertProfiles(rows)) {
            // Insert failed: release the ID range and leave profiles unregistered.
            for (int i = 0; i < n; ++i) {
                identityMap.erase(firstId + i);
                toAdd[i]->id = -1;
                toAdd[i]->gid = -1;
            }
            return false;
        }

        // Only now publish the new profiles in identityMap.
        for (int i = 0; i < n; ++i) {
            int id = firstId + i;
            identityMap[id] = std::weak_ptr<Profile>(toAdd[i]);
        }

        QList<int> profileIDs;
        for (const auto& profile : toAdd) {
            profileIDs << profile->id;
        }
        group->AddProfileBatch(profileIDs);
        dataManager->groupsRepo->Save(group);

        return true;
    }

    std::shared_ptr<Profile> ProfilesRepo::GetProfile(int id) const {
        QMutexLocker locker(&mutex);
        if (auto it = identityMap.find(id); it != identityMap.end()) {
            if (auto shared = it->second.lock()) return shared;
            identityMap.erase(it);
        }
        auto profile = loadFromDatabase(id);
        if (!profile) return nullptr;
        identityMap[id] = std::weak_ptr<Profile>(profile);
        return profile;
    }

    std::map<int, std::shared_ptr<Profile>> ProfilesRepo::loadProfilesByIdsChunk(const QList<int>& chunkIds) const {
        std::map<int, std::shared_ptr<Profile>> result;
        if (chunkIds.isEmpty()) return result;
        QString idList;
        for (int i = 0; i < chunkIds.size(); ++i) {
            if (i > 0) idList += ",";
            idList += QString::number(chunkIds[i]);
        }
        std::string sql = "SELECT id, type, name, gid, latency, latency_at, dl_speed, ul_speed, test_country, "
                         "ip_out, outbound_json, traffic_dl, traffic_up, dl_bps, ul_bps FROM profiles WHERE id IN (" +
                         idList.toStdString() + ") ORDER BY id";
        auto query = db.query(sql);
        if (!query) return result;
        while (query->executeStep()) {
            auto profile = profileFromRow(*query);
            result[profile->id] = std::move(profile);
        }
        return result;
    }

    QList<std::shared_ptr<Profile>> ProfilesRepo::GetProfileBatch(QList<int> ids) {
        QList<std::shared_ptr<Profile>> profiles;
        if (ids.isEmpty()) return profiles;

        std::map<int, std::shared_ptr<Profile>> byId;
        QList<int> missingIds;
        QList<std::shared_ptr<Profile>> materialized;
        QMutexLocker locker(&mutex);
        for (int id : ids) {
            auto it = identityMap.find(id);
            if (it != identityMap.end()) {
                if (auto shared = it->second.lock()) {
                    byId[id] = shared;
                    continue;
                }
                identityMap.erase(it);
            }
            missingIds.append(id);
        }
        if (missingIds.isEmpty()) {
            for (int id : ids) {
                auto it = byId.find(id);
                if (it != byId.end()) profiles.push_back(it->second);
            }
            return profiles;
        }

        for (int off = 0; off < missingIds.size(); off += Configs::BATCH_LIMIT_READ) {
            int end = std::min(off + Configs::BATCH_LIMIT_READ, static_cast<int>(missingIds.size()));
            auto chunk = missingIds.sliced(off, end - off);
            std::map<int, std::shared_ptr<Profile>> loaded = loadProfilesByIdsChunk(chunk);
            for (auto& p : loaded) {
                materialized.append(p.second);
                byId[p.first] = std::move(p.second);
            }
        }
        loadTestMarkers(materialized);
        for (const auto& p : byId) {
            identityMap[p.first] = std::weak_ptr<Profile>(p.second);
        }
        for (int id : ids) {
            auto it = byId.find(id);
            if (it != byId.end()) profiles.push_back(it->second);
        }
        return profiles;
    }

    QList<std::pair<int, QString> > ProfilesRepo::GetProfileIDNameMappedBatch(QList<int> ids) {
        QList<std::pair<int, QString> > result;
        if (ids.isEmpty()) return result;

        std::map<int, QString> idToName;

        for (int off = 0; off < ids.size(); off += Configs::BATCH_LIMIT_READ) {
            const int end = std::min(off + Configs::BATCH_LIMIT_READ, static_cast<int>(ids.size()));
            const auto chunk = ids.sliced(off, end - off);
            if (chunk.isEmpty()) continue;

            QString idList;
            for (int i = 0; i < chunk.size(); ++i) {
                if (i > 0) idList += ",";
                idList += QString::number(chunk[i]);
            }
            const std::string sql = "SELECT id, name FROM profiles WHERE id IN (" + idList.toStdString() + ") ORDER BY id";
            auto query = db.query(sql);
            if (!query) continue;
            while (query->executeStep()) {
                const int id = query->getColumn(0).getInt();
                idToName[id] = QString::fromStdString(query->getColumn(1).getText());
            }
        }

        for (int id : ids) {
            const auto it = idToName.find(id);
            if (it != idToName.end()) {
                result.append({it->first, it->second});
            }
        }
        return result;
    }

    std::shared_ptr<Profile> ProfilesRepo::GetProfileByName(const QString& name) {
        // Query by name using the index
        auto query = db.query("SELECT id FROM profiles WHERE name = ? LIMIT 1", name.toStdString());
        if (!query || !query->executeStep()) {
            return nullptr;
        }
        
        int id = query->getColumn(0).getInt();
        return GetProfile(id);
    }

    QList<std::pair<int, QString> > ProfilesRepo::GetAllProfileIDNameMapped() {
        auto query = db.query("SELECT id, name FROM profiles ORDER BY id");
        if (!query) return {};
        QList<std::pair<int, QString> > res;
        while (query->executeStep()) {
            res.append({query->getColumn(0).getInt(), QString(query->getColumn(1).getString().c_str())});
        }
        return res;
    }

    QStringList ProfilesRepo::GetAllProfileNames() {
        auto query = db.query("SELECT name FROM profiles ORDER BY id");
        if (!query) return {};
        QStringList names;
        while (query->executeStep()) {
            names.append(QString(query->getColumn(0).getString().c_str()));
        }
        return names;
    }

    bool ProfilesRepo::BatchDeleteProfiles(QList<int>& ids, bool stopRunningProfile) {
        QSet<int> groupIDs;
        if (ids.contains(dataManager->settingsRepo->started_id)) {
            if (stopRunningProfile) GetMainWindow()->profile_stop(false, true, false);
            else ids.removeAll(dataManager->settingsRepo->started_id);
        }
        auto profiles = GetProfileBatch(ids);
        for (const auto& ent : profiles) {
            groupIDs.insert(ent->gid);
        }
        for (auto groupID : groupIDs) {
            auto group = dataManager->groupsRepo->GetGroup(groupID);
            if (!group) {
                MW_show_log("Could not find group with id " + Int2String(groupID));
                return false;
            }
            group->RemoveProfileBatch(ids);
            dataManager->groupsRepo->Save(group);
        }
        QMutexLocker locker(&mutex);
        for (int id : ids) identityMap.erase(id);
        if (!ids.isEmpty()) {
            std::vector<int> idVec(ids.begin(), ids.end());
            db.execDeleteByIdIn("profiles", "id", idVec);
        }
        return true;
    }

    // One batch per source group, not one call per profile: Group::AddProfile and
    // Group::RemoveProfile each scan the whole membership list, and the pool group
    // holds six figures of them - so moving m profiles would cost n*m comparisons
    // before a single row was written.
    int ProfilesRepo::MoveProfilesToGroup(const QList<int>& ids, int toGroupID) {
        if (ids.isEmpty()) return 0;
        auto target = dataManager->groupsRepo->GetGroup(toGroupID);
        if (target == nullptr) return 0;

        auto profiles = GetProfileBatch(ids);
        std::map<int, QList<int>> fromGroups; // current gid -> ids leaving it
        QList<std::shared_ptr<Profile>> moved;
        QList<int> movedIDs;
        for (const auto& profile : profiles) {
            if (profile == nullptr || profile->gid == toGroupID) continue;
            fromGroups[profile->gid].append(profile->id);
            profile->gid = toGroupID;
            moved.append(profile);
            movedIDs.append(profile->id);
        }
        if (moved.isEmpty()) return 0;

        for (const auto& [gid, leaving] : fromGroups) {
            auto from = dataManager->groupsRepo->GetGroup(gid);
            if (from == nullptr) continue;
            from->RemoveProfileBatch(leaving);
            dataManager->groupsRepo->Save(from);
        }
        target->AddProfileBatch(movedIDs);
        // Synchronous: the caller redraws the list from these very rows the
        // moment this returns, and a write still in flight would race it.
        SaveBatchNow(moved);
        dataManager->groupsRepo->Save(target);
        return static_cast<int>(moved.size());
    }

    QList<int> ProfilesRepo::GetAllProfileIds() const {
        QList<int> ids;
        auto query = db.query("SELECT id FROM profiles ORDER BY id");
        if (query) {
            while (query->executeStep()) {
                ids.append(query->getColumn(0).getInt());
            }
        }
        return ids;
    }

    QList<int> ProfilesRepo::GetProfileIdsByType(const QString& type) const {
        QList<int> ids;
        auto query = db.query("SELECT id FROM profiles WHERE type = ? ORDER BY id", type.toStdString());
        if (query) {
            while (query->executeStep()) {
                ids.append(query->getColumn(0).getInt());
            }
        }
        return ids;
    }

    int ProfilesRepo::NewProfileID() const {
        // Atomically increment and get the new ID using RETURNING clause (DB atomic, no lock required)
        auto query = db.query("UPDATE entity_ids SET profile_last_id = profile_last_id + 1 RETURNING profile_last_id");
        if (query && query->executeStep()) {
            return query->getColumn(0).getInt();
        }
        return 0;
    }

    int ProfilesRepo::NewProfileIDRange(int n) const {
        if (n <= 0) return 0;
        // Atomically reserve n IDs; RETURNING gives the new value (old + n), so first ID = newValue - n + 1
        auto query = db.query("UPDATE entity_ids SET profile_last_id = profile_last_id + ? RETURNING profile_last_id", n);
        if (query && query->executeStep()) {
            int newValue = query->getColumn(0).getInt();
            return newValue - n + 1;
        }
        return 0;
    }

    bool ProfilesRepo::Save(const std::shared_ptr<Profile>& profile) {
        if (!profile || profile->id < 0) {
            return false;
        }
        
        QMutexLocker locker(&mutex);
        saveToDatabase(profile.get(), profile->id);
        identityMap[profile->id] = std::weak_ptr<Profile>(profile);
        
        return true;
    }

    bool ProfilesRepo::SaveTestMarkersBatch(const QList<QPair<int, ProfileTestMarker>>& entries) {
        if (entries.isEmpty()) return true;
        QList<int> ids;
        QSet<int> seen;
        for (const auto& entry : entries) {
            if (entry.first < 0 || entry.second.stage_id.isEmpty() || seen.contains(entry.first)) continue;
            seen.insert(entry.first);
            ids.append(entry.first);
        }
        const auto profiles = GetProfileBatch(ids);
        QHash<int, std::shared_ptr<Profile>> byID;
        for (const auto& profile : profiles) {
            if (profile != nullptr) byID.insert(profile->id, profile);
        }

        {
            std::lock_guard lock(mutex);
            try {
                db.execThrow("BEGIN IMMEDIATE");
                for (const auto& entry : entries) {
                    if (!byID.contains(entry.first) || entry.second.stage_id.isEmpty()) continue;
                    const auto& marker = entry.second;
                    db.execThrow(R"(
                        INSERT INTO profile_test_markers
                            (profile_id, stage_id, passed, measured_at, reason, latency_ms, dl_bps, ul_bps)
                        VALUES (?, ?, ?, ?, ?, ?, ?, ?)
                        ON CONFLICT(profile_id, stage_id) DO UPDATE SET
                            passed = excluded.passed,
                            measured_at = excluded.measured_at,
                            reason = excluded.reason,
                            latency_ms = excluded.latency_ms,
                            dl_bps = excluded.dl_bps,
                            ul_bps = excluded.ul_bps
                    )",
                                 entry.first,
                                 marker.stage_id.toStdString(),
                                 marker.passed ? 1 : 0,
                                 static_cast<long long>(marker.measured_at),
                                 marker.reason.toStdString(),
                                 static_cast<long long>(marker.latency_ms),
                                 static_cast<long long>(marker.dl_bps),
                                 static_cast<long long>(marker.ul_bps));
                }
                db.execThrow("COMMIT");
            } catch (std::exception& e) {
                try { db.execThrow("ROLLBACK"); } catch (...) {}
                NotifyError("SaveTestMarkersBatch", e);
                return false;
            }
        }

        // Publish to the identity map only after the durable transaction has
        // committed, so a failed write cannot look successful until restart.
        for (const auto& entry : entries) {
            const auto profile = byID.value(entry.first);
            if (profile != nullptr) profile->SetTestMarker(entry.second);
        }
        return true;
    }

    void ProfilesRepo::ClearTestMarkersBatch(const QList<int>& profileIDs) {
        if (profileIDs.isEmpty()) return;
        const auto profiles = GetProfileBatch(profileIDs);
        bool committed = false;
        {
            std::lock_guard lock(mutex);
            try {
                db.execThrow("BEGIN IMMEDIATE");
                for (int off = 0; off < profileIDs.size(); off += Configs::BATCH_LIMIT_READ) {
                    const int end = std::min(off + Configs::BATCH_LIMIT_READ,
                                             static_cast<int>(profileIDs.size()));
                    QString idList;
                    for (const int id : profileIDs.sliced(off, end - off)) {
                        if (id < 0) continue;
                        if (!idList.isEmpty()) idList += QStringLiteral(",");
                        idList += QString::number(id);
                    }
                    if (idList.isEmpty()) continue;
                    db.execThrow("DELETE FROM profile_test_markers WHERE profile_id IN (" +
                                 idList.toStdString() + ")");
                }
                db.execThrow("COMMIT");
                committed = true;
            } catch (std::exception& e) {
                try { db.execThrow("ROLLBACK"); } catch (...) {}
                NotifyError("ClearTestMarkersBatch", e);
            }
        }
        if (!committed) return;
        for (const auto& profile : profiles) {
            if (profile != nullptr) profile->ClearTestMarkers();
        }
    }

    bool ProfilesRepo::SaveTraffic(const std::shared_ptr<Profile>& profile) {
        if (!profile || profile->id < 0) {
            return false;
        }
        const int id = profile->id;
        const long long dl = static_cast<long long>(profile->traffic_downlink);
        const long long up = static_cast<long long>(profile->traffic_uplink);
        runOnNewThread([=, this] {
            db.exec("UPDATE profiles SET traffic_dl = ?, traffic_up = ? WHERE id = ?", dl, up, id);
        });
        return true;
    }

    void ProfilesRepo::SaveTrafficBatch(const QList<std::shared_ptr<Profile>>& profiles) {
        QList<std::shared_ptr<Profile>> valid;
        for (const auto& p : profiles) {
            if (p && p->id >= 0) valid.append(p);
        }
        if (valid.isEmpty()) return;
        QMutexLocker locker(&mutex);
        try {
            db.execThrow("BEGIN IMMEDIATE");
            for (const auto& p : valid) {
                db.execThrow("UPDATE profiles SET traffic_dl = ?, traffic_up = ? WHERE id = ?",
                             static_cast<long long>(p->traffic_downlink),
                             static_cast<long long>(p->traffic_uplink),
                             p->id);
            }
            db.execThrow("COMMIT");
        } catch (std::exception& e) {
            try { db.execThrow("ROLLBACK"); } catch (...) {}
            NotifyError("SaveTrafficBatch", e);
        }
    }

    void ProfilesRepo::SaveBatchNow(const QList<std::shared_ptr<Profile>>& profiles) {
        QList<std::shared_ptr<Profile>> valid;
        for (const auto& p : profiles) {
            if (p && p->id >= 0) valid.append(p);
        }
        if (valid.isEmpty()) return;
        std::vector<ProfileInsertRow> rows;
        rows.reserve(valid.size());
        for (const auto& p : valid) {
            rows.push_back(profileToInsertRow(p.get(), p->id, p->gid));
        }
        QMutexLocker locker(&mutex);
        db.execBatchReplaceProfiles(rows);
        for (const auto& p : valid) {
            identityMap[p->id] = std::weak_ptr<Profile>(p);
        }
    }

    void ProfilesRepo::SaveBatch(const QList<std::shared_ptr<Profile>>& profiles) {
        runOnNewThread([=, this] { SaveBatchNow(profiles); });
    }
}
