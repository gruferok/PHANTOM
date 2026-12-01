#pragma once

#include "Database.h"
#include "include/testing/pipeline/TestCheckpoint.h"

#include <mutex>
#include <optional>
#include <vector>

namespace Configs {

class TestCheckpointsRepo {
public:
    explicit TestCheckpointsRepo(Database& database);

    bool Save(const TestCheckpointRecord& record) const;
    [[nodiscard]] std::optional<TestCheckpointRecord> Load(int groupId) const;
    [[nodiscard]] std::vector<TestCheckpointRecord> ListAll() const;
    bool Clear(int groupId) const;
    bool ClearAll() const;

private:
    void createTables() const;

    Database& db;
    mutable std::mutex mutex;
};

} // namespace Configs
