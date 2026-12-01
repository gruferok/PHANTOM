#pragma once

#include "Database.h"
#include "include/database/SettingsRepo.h"
#include <string>
#include <memory>

namespace Configs {
    class RoutesRepo;
    class GroupsRepo;
    class ProfilesRepo;
    class TrafficStatsRepo;
    class SubIdentitiesRepo;
    class ServiceChecksRepo;
    class PipelinePlansRepo;
    class PoolSourcesRepo;
    // v2: subscription blacklist
    class BlacklistRepo;
    class TestCheckpointsRepo;

    void initDB(const std::string& dbPath);

    class DatabaseManager {
    private:
        Database db;
        // Separate database file for the traffic-statistics module, so its
        // write volume never contends with vital profile/group operations.
        Database statsDb;

        static void createEntityIdsTable(Database& db);
        // True if entity_ids already carries the column (for migrations).
        static bool entityIdColumnExists(Database& db, const char* columnName);
        // Derive the stats database path (throne_stats.db) as a sibling of the
        // main database file.
        static std::string deriveStatsDbPath(const std::string& dbPath);
        void initializeRepos();
    public:
        std::unique_ptr<ProfilesRepo> profilesRepo;
        std::unique_ptr<GroupsRepo> groupsRepo;
        std::unique_ptr<RoutesRepo> routesRepo;
        std::unique_ptr<SettingsRepo> settingsRepo;
        std::unique_ptr<TrafficStatsRepo> trafficStatsRepo;
        std::unique_ptr<SubIdentitiesRepo> subIdentitiesRepo;
        std::unique_ptr<ServiceChecksRepo> serviceChecksRepo;
        std::unique_ptr<PipelinePlansRepo> pipelinePlansRepo;
        std::unique_ptr<PoolSourcesRepo> poolSourcesRepo;
        // v2: subscription blacklist
        std::unique_ptr<BlacklistRepo> blacklistRepo;
        std::unique_ptr<TestCheckpointsRepo> testCheckpointsRepo;

        explicit DatabaseManager(const std::string& dbPath);
        ~DatabaseManager() = default;

        // Call once, after the UI is up.
        void RunDeferredMaintenance();
        
        // Non-copyable
        DatabaseManager(const DatabaseManager&) = delete;
        DatabaseManager& operator=(const DatabaseManager&) = delete;
        
        // Get the underlying Database reference (for repos to access entity_ids table)
        Database& getDatabase() { return db; }
        const Database& getDatabase() const { return db; }
    };

    inline DatabaseManager* dataManager;
}
