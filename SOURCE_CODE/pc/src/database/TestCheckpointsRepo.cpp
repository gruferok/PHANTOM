#include "include/database/TestCheckpointsRepo.h"

#include <QDateTime>

namespace Configs {

TestCheckpointsRepo::TestCheckpointsRepo(Database& database) : db(database) {
    createTables();
}

void TestCheckpointsRepo::createTables() const {
    db.exec(R"(
        CREATE TABLE IF NOT EXISTS test_checkpoints (
            group_id INTEGER PRIMARY KEY,
            plan_id INTEGER NOT NULL DEFAULT -1,
            mode TEXT NOT NULL DEFAULT 'pipeline',
            stage_index INTEGER NOT NULL DEFAULT 0,
            total_stages INTEGER NOT NULL DEFAULT 0,
            stage_id TEXT NOT NULL DEFAULT '',
            target_ids TEXT NOT NULL DEFAULT '',
            completed_ids TEXT NOT NULL DEFAULT '',
            alive_ids TEXT NOT NULL DEFAULT '',
            rejected_ids TEXT NOT NULL DEFAULT '',
            reasons_text TEXT NOT NULL DEFAULT '',
            rescued_chains TEXT NOT NULL DEFAULT '',
            updated_at INTEGER NOT NULL DEFAULT 0
        )
    )");
}

bool TestCheckpointsRepo::Save(const TestCheckpointRecord& record) const {
    if (record.groupId < 0) return false;
    std::lock_guard<std::mutex> lock(mutex);
    const std::int64_t ts = record.updatedAt > 0 ? record.updatedAt : QDateTime::currentSecsSinceEpoch();
    db.exec(
        "INSERT INTO test_checkpoints ("
        "group_id, plan_id, mode, stage_index, total_stages, stage_id, "
        "target_ids, completed_ids, alive_ids, rejected_ids, "
        "reasons_text, rescued_chains, updated_at"
        ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(group_id) DO UPDATE SET "
        "plan_id = excluded.plan_id, "
        "mode = excluded.mode, "
        "stage_index = excluded.stage_index, "
        "total_stages = excluded.total_stages, "
        "stage_id = excluded.stage_id, "
        "target_ids = excluded.target_ids, "
        "completed_ids = excluded.completed_ids, "
        "alive_ids = excluded.alive_ids, "
        "rejected_ids = excluded.rejected_ids, "
        "reasons_text = excluded.reasons_text, "
        "rescued_chains = excluded.rescued_chains, "
        "updated_at = excluded.updated_at",
        record.groupId,
        record.planId,
        record.mode,
        record.stageIndex,
        record.totalStages,
        record.stageId,
        SerializeIntList(record.targetIds),
        SerializeIntList(record.completedIds),
        SerializeIntList(record.aliveIds),
        SerializeIntList(record.rejectedIds),
        SerializeReasons(record.reasons),
        SerializeChains(record.rescuedChains),
        static_cast<long long>(ts));
    return true;
}

std::optional<TestCheckpointRecord> TestCheckpointsRepo::Load(const int groupId) const {
    if (groupId < 0) return std::nullopt;
    std::lock_guard<std::mutex> lock(mutex);
    auto q = db.query(
        "SELECT group_id, plan_id, mode, stage_index, total_stages, stage_id, "
        "target_ids, completed_ids, alive_ids, rejected_ids, "
        "reasons_text, rescued_chains, updated_at "
        "FROM test_checkpoints WHERE group_id = ?",
        groupId);
    if (!q || !q->executeStep()) return std::nullopt;
    TestCheckpointRecord rec;
    rec.groupId = q->getColumn(0).getInt();
    rec.planId = q->getColumn(1).getInt();
    rec.mode = q->getColumn(2).getString();
    rec.stageIndex = q->getColumn(3).getInt();
    rec.totalStages = q->getColumn(4).getInt();
    rec.stageId = q->getColumn(5).getString();
    rec.targetIds = ParseIntList(q->getColumn(6).getString());
    rec.completedIds = ParseIntList(q->getColumn(7).getString());
    rec.aliveIds = ParseIntList(q->getColumn(8).getString());
    rec.rejectedIds = ParseIntList(q->getColumn(9).getString());
    rec.reasons = ParseReasons(q->getColumn(10).getString());
    rec.rescuedChains = ParseChains(q->getColumn(11).getString());
    rec.updatedAt = q->getColumn(12).getInt64();
    return rec;
}

std::vector<TestCheckpointRecord> TestCheckpointsRepo::ListAll() const {
    std::lock_guard<std::mutex> lock(mutex);
    std::vector<TestCheckpointRecord> list;
    auto q = db.query(
        "SELECT group_id, plan_id, mode, stage_index, total_stages, stage_id, "
        "target_ids, completed_ids, alive_ids, rejected_ids, "
        "reasons_text, rescued_chains, updated_at "
        "FROM test_checkpoints ORDER BY updated_at ASC");
    if (!q) return list;
    while (q->executeStep()) {
        TestCheckpointRecord rec;
        rec.groupId = q->getColumn(0).getInt();
        rec.planId = q->getColumn(1).getInt();
        rec.mode = q->getColumn(2).getString();
        rec.stageIndex = q->getColumn(3).getInt();
        rec.totalStages = q->getColumn(4).getInt();
        rec.stageId = q->getColumn(5).getString();
        rec.targetIds = ParseIntList(q->getColumn(6).getString());
        rec.completedIds = ParseIntList(q->getColumn(7).getString());
        rec.aliveIds = ParseIntList(q->getColumn(8).getString());
        rec.rejectedIds = ParseIntList(q->getColumn(9).getString());
        rec.reasons = ParseReasons(q->getColumn(10).getString());
        rec.rescuedChains = ParseChains(q->getColumn(11).getString());
        rec.updatedAt = q->getColumn(12).getInt64();
        list.push_back(std::move(rec));
    }
    return list;
}

bool TestCheckpointsRepo::Clear(const int groupId) const {
    if (groupId < 0) return false;
    std::lock_guard<std::mutex> lock(mutex);
    db.exec("DELETE FROM test_checkpoints WHERE group_id = ?", groupId);
    return true;
}

bool TestCheckpointsRepo::ClearAll() const {
    std::lock_guard<std::mutex> lock(mutex);
    db.exec("DELETE FROM test_checkpoints");
    return true;
}

} // namespace Configs
