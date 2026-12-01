#include "include/testing/pipeline/TestCheckpoint.h"

#include <sqlite3.h>

#include <cassert>
#include <iostream>

using namespace Configs;

int main() {
    sqlite3* db = nullptr;
    assert(sqlite3_open(":memory:", &db) == SQLITE_OK);
    assert(EnsureTestCheckpointsSchema(db));

    TestCheckpointRecord rec;
    rec.groupId = 7;
    rec.planId = 3;
    rec.mode = "pipeline";
    rec.stageIndex = 1;
    rec.totalStages = 4;
    rec.stageId = "service_check";
    rec.targetIds = {10, 11, 12, 13};
    rec.completedIds = {10, 11};
    rec.aliveIds = {10, 12, 13};
    rec.rejectedIds = {11};
    rec.reasons[11] = "timeout\nline2\tcol";
    rec.rescuedChains[99] = 12;
    rec.updatedAt = 1700000000;

    assert(UpsertTestCheckpoint(db, rec));

    TestCheckpointRecord loaded;
    assert(LoadTestCheckpoint(db, 7, loaded));
    assert(loaded.groupId == 7);
    assert(loaded.planId == 3);
    assert(loaded.mode == "pipeline");
    assert(loaded.stageIndex == 1);
    assert(loaded.stageId == "service_check");
    assert((loaded.targetIds == std::vector<int>{10, 11, 12, 13}));
    assert((loaded.completedIds == std::vector<int>{10, 11}));
    assert((loaded.aliveIds == std::vector<int>{10, 12, 13}));
    assert((loaded.rejectedIds == std::vector<int>{11}));
    assert(loaded.reasons.at(11) == "timeout\nline2\tcol");
    assert(loaded.rescuedChains.at(99) == 12);

    auto rem = ComputeRemainingIds(loaded.targetIds, loaded.completedIds);
    assert((rem == std::vector<int>{12, 13}));

    AppendUniqueCompletedIds(loaded.completedIds, {11, 12});
    assert((loaded.completedIds == std::vector<int>{10, 11, 12}));
    assert(UpsertTestCheckpoint(db, loaded));

    auto all = ListAllTestCheckpoints(db);
    assert(all.size() == 1);
    assert(DeleteTestCheckpoint(db, 7));
    assert(!LoadTestCheckpoint(db, 7, loaded));

    sqlite3_close(db);
    std::cout << "TestCheckpointTest passed\n";
    return 0;
}
