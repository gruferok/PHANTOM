#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct sqlite3;

namespace Configs {

struct TestCheckpointRecord {
    int groupId = -1;
    int planId = -1;
    std::string mode = "pipeline"; // "pipeline", "url", "speed"
    int stageIndex = 0;            // 0-based stage index
    int totalStages = 0;
    std::string stageId;
    std::vector<int> targetIds;
    std::vector<int> completedIds;
    std::vector<int> aliveIds;
    std::vector<int> rejectedIds;
    std::map<int, std::string> reasons;
    std::map<int, int> rescuedChains; // chainProfileId -> candidateId
    std::int64_t updatedAt = 0;
};

std::string SerializeIntList(const std::vector<int>& ids);
std::vector<int> ParseIntList(const std::string& encoded);

std::string SerializeReasons(const std::map<int, std::string>& reasons);
std::map<int, std::string> ParseReasons(const std::string& encoded);

std::string SerializeChains(const std::map<int, int>& chains);
std::map<int, int> ParseChains(const std::string& encoded);

std::vector<int> ComputeRemainingIds(const std::vector<int>& targetIds, const std::vector<int>& completedIds);
void AppendUniqueCompletedIds(std::vector<int>& completedIds, const std::vector<int>& newlyDone);

// Direct SQLite helpers shared by TestCheckpointsRepo and unit tests.
bool EnsureTestCheckpointsSchema(sqlite3* db);
bool UpsertTestCheckpoint(sqlite3* db, const TestCheckpointRecord& record);
bool LoadTestCheckpoint(sqlite3* db, int groupId, TestCheckpointRecord& out);
std::vector<TestCheckpointRecord> ListAllTestCheckpoints(sqlite3* db);
bool DeleteTestCheckpoint(sqlite3* db, int groupId);
bool DeleteAllTestCheckpoints(sqlite3* db);

} // namespace Configs
