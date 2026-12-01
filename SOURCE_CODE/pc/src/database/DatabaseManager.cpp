#include "include/database/BlacklistRepo.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/PipelinePlansRepo.h"
#include "include/database/PoolSourcesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/ServiceChecksRepo.h"
#include "include/database/SubIdentitiesRepo.h"
#include "include/database/TestCheckpointsRepo.h"
#include "include/database/TrafficStatsRepo.h"

#include "include/global/Configs.hpp"

#include <QDir>
#include <QFileInfo>
#include <QThread>

namespace Configs {
    std::string DatabaseManager::deriveStatsDbPath(const std::string& dbPath) {
        const QFileInfo fi(QString::fromStdString(dbPath));
        return QDir(fi.absolutePath()).filePath("throne_stats.db").toStdString();
    }

    DatabaseManager::DatabaseManager(const std::string& dbPath)
        : db(dbPath), statsDb(deriveStatsDbPath(dbPath), true) {
        // Create entity IDs table first (before repos are initialized)
        createEntityIdsTable(db);
        
        // Initialize repos after entity_ids table is created
        initializeRepos();
    }

    void DatabaseManager::createEntityIdsTable(Database& db) {
        // Create table to track last used ID for each entity type
        // Single row with separate columns for each entity type
        db.exec(R"(
            CREATE TABLE IF NOT EXISTS entity_ids (
                profile_last_id INTEGER NOT NULL DEFAULT 0,
                group_last_id INTEGER NOT NULL DEFAULT 0,
                route_profile_last_id INTEGER NOT NULL DEFAULT 0
            )
        )");
        
        // Initialize entity IDs if table is empty (insert a single row with all zeros)
        auto checkQuery = db.query("SELECT COUNT(*) FROM entity_ids");
        int count = 0;
        if (checkQuery && checkQuery->executeStep()) {
            count = checkQuery->getColumn(0).getInt();
        }
        
        if (count == 0) {
            db.exec(R"(
                INSERT INTO entity_ids (profile_last_id, group_last_id, route_profile_last_id)
                VALUES (0, 0, 0)
            )");
        }

        // PHANTOM entity counters. Added by migration so databases created by
        // upstream Throne keep opening.
        // v2: subscription blacklist adds blacklist_last_id to this list.
        for (const char* column : {"sub_identity_last_id", "pipeline_plan_last_id", "service_check_last_id",
                                   "pool_source_last_id", "blacklist_last_id"}) {
            if (entityIdColumnExists(db, column)) continue;
            db.exec(std::string("ALTER TABLE entity_ids ADD COLUMN ") + column + " INTEGER NOT NULL DEFAULT 0");
        }
    }

    bool DatabaseManager::entityIdColumnExists(Database& db, const char* columnName) {
        auto pragma = db.query("PRAGMA table_info(entity_ids)");
        if (!pragma) return false;
        while (pragma->executeStep()) {
            if (pragma->getColumn(1).getText() == std::string(columnName)) return true;
        }
        return false;
    }
    
    void DatabaseManager::RunDeferredMaintenance() {
        runOnNewThread([this] {
            QThread::msleep(MAINTENANCE_DELAY_MS);
            db.RunMaintenance();
            statsDb.RunMaintenance();
        });
    }

    void DatabaseManager::initializeRepos() {
        profilesRepo = std::make_unique<ProfilesRepo>(db);
        groupsRepo = std::make_unique<GroupsRepo>(db);
        routesRepo = std::make_unique<RoutesRepo>(db);
        settingsRepo = std::make_unique<SettingsRepo>(db);
        trafficStatsRepo = std::make_unique<TrafficStatsRepo>(statsDb);
        // After groupsRepo: seeding presets touches `groups` to clear dangling
        // identity references, so that table must already exist.
        subIdentitiesRepo = std::make_unique<SubIdentitiesRepo>(db);
        serviceChecksRepo = std::make_unique<ServiceChecksRepo>(db);
        // After serviceChecksRepo: the shipped plan's service-check stage is
        // seeded with the built-in AI Studio probe, which has to exist first.
        QList<int> defaultServiceChecks;
        if (const int aiStudioID = serviceChecksRepo->BuiltinAiStudioID(); aiStudioID >= 0) {
            defaultServiceChecks.append(aiStudioID);
        }
        pipelinePlansRepo = std::make_unique<PipelinePlansRepo>(db, defaultServiceChecks);
        // After profilesRepo: pool_members carries a foreign key to profiles(id).
        poolSourcesRepo = std::make_unique<PoolSourcesRepo>(db);
        // v2: subscription blacklist. No foreign key of its own - the rows
        // outlive the profiles on purpose, that being the whole point - so it
        // only needs entity_ids, created before this runs.
        blacklistRepo = std::make_unique<BlacklistRepo>(db);
        testCheckpointsRepo = std::make_unique<TestCheckpointsRepo>(db);
    }
}
