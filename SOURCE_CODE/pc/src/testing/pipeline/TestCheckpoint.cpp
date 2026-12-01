#include "include/testing/pipeline/TestCheckpoint.h"

#include <sqlite3.h>

#include <cstdlib>
#include <sstream>
#include <unordered_set>

namespace Configs {
namespace {

std::string escapeField(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (char ch : raw) {
        if (ch == '\\') out += "\\\\";
        else if (ch == '\n') out += "\\n";
        else if (ch == '\t') out += "\\t";
        else out += ch;
    }
    return out;
}

std::string unescapeField(const std::string& encoded) {
    std::string out;
    out.reserve(encoded.size());
    for (std::size_t i = 0; i < encoded.size(); ++i) {
        if (encoded[i] == '\\' && i + 1 < encoded.size()) {
            const char next = encoded[++i];
            if (next == 'n') out += '\n';
            else if (next == 't') out += '\t';
            else out += next;
        } else {
            out += encoded[i];
        }
    }
    return out;
}

std::string columnText(sqlite3_stmt* stmt, int col) {
    const unsigned char* txt = sqlite3_column_text(stmt, col);
    return txt ? reinterpret_cast<const char*>(txt) : "";
}

} // namespace

std::string SerializeIntList(const std::vector<int>& ids) {
    std::ostringstream oss;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (i > 0) oss << ',';
        oss << ids[i];
    }
    return oss.str();
}

std::vector<int> ParseIntList(const std::string& encoded) {
    std::vector<int> out;
    if (encoded.empty()) return out;
    std::stringstream ss(encoded);
    std::string item;
    while (std::getline(ss, item, ',')) {
        if (item.empty()) continue;
        char* endPtr = nullptr;
        const long v = std::strtol(item.c_str(), &endPtr, 10);
        if (endPtr != item.c_str() && *endPtr == '\0') {
            out.push_back(static_cast<int>(v));
        }
    }
    return out;
}

std::string SerializeReasons(const std::map<int, std::string>& reasons) {
    std::ostringstream oss;
    bool first = true;
    for (const auto& [id, text] : reasons) {
        if (!first) oss << '\n';
        first = false;
        oss << id << '\t' << escapeField(text);
    }
    return oss.str();
}

std::map<int, std::string> ParseReasons(const std::string& encoded) {
    std::map<int, std::string> out;
    if (encoded.empty()) return out;
    std::stringstream ss(encoded);
    std::string line;
    while (std::getline(ss, line)) {
        const std::size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        char* endPtr = nullptr;
        const long id = std::strtol(line.substr(0, tab).c_str(), &endPtr, 10);
        if (endPtr == line.c_str() || *endPtr != '\0') continue;
        out[static_cast<int>(id)] = unescapeField(line.substr(tab + 1));
    }
    return out;
}

std::string SerializeChains(const std::map<int, int>& chains) {
    std::ostringstream oss;
    bool first = true;
    for (const auto& [chainId, candidateId] : chains) {
        if (!first) oss << ',';
        first = false;
        oss << chainId << ':' << candidateId;
    }
    return oss.str();
}

std::map<int, int> ParseChains(const std::string& encoded) {
    std::map<int, int> out;
    if (encoded.empty()) return out;
    std::stringstream ss(encoded);
    std::string item;
    while (std::getline(ss, item, ',')) {
        const std::size_t colon = item.find(':');
        if (colon == std::string::npos) continue;
        char* e1 = nullptr;
        char* e2 = nullptr;
        const long chainId = std::strtol(item.substr(0, colon).c_str(), &e1, 10);
        const long candId = std::strtol(item.substr(colon + 1).c_str(), &e2, 10);
        if (e1 != item.c_str() && *e1 == '\0' && e2 != item.c_str() + colon + 1 && *e2 == '\0') {
            out[static_cast<int>(chainId)] = static_cast<int>(candId);
        }
    }
    return out;
}

std::vector<int> ComputeRemainingIds(const std::vector<int>& targetIds, const std::vector<int>& completedIds) {
    std::unordered_set<int> done(completedIds.begin(), completedIds.end());
    std::vector<int> remaining;
    remaining.reserve(targetIds.size());
    for (int id : targetIds) {
        if (!done.contains(id)) {
            remaining.push_back(id);
        }
    }
    return remaining;
}

void AppendUniqueCompletedIds(std::vector<int>& completedIds, const std::vector<int>& newlyDone) {
    std::unordered_set<int> seen(completedIds.begin(), completedIds.end());
    for (int id : newlyDone) {
        if (seen.insert(id).second) {
            completedIds.push_back(id);
        }
    }
}

bool EnsureTestCheckpointsSchema(sqlite3* db) {
    if (!db) return false;
    static const char* kSql = R"(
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
    )";
    return sqlite3_exec(db, kSql, nullptr, nullptr, nullptr) == SQLITE_OK;
}

bool UpsertTestCheckpoint(sqlite3* db, const TestCheckpointRecord& record) {
    if (!db || record.groupId < 0) return false;
    static const char* kSql = R"(
        INSERT INTO test_checkpoints (
            group_id, plan_id, mode, stage_index, total_stages, stage_id,
            target_ids, completed_ids, alive_ids, rejected_ids,
            reasons_text, rescued_chains, updated_at
        ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT(group_id) DO UPDATE SET
            plan_id = excluded.plan_id,
            mode = excluded.mode,
            stage_index = excluded.stage_index,
            total_stages = excluded.total_stages,
            stage_id = excluded.stage_id,
            target_ids = excluded.target_ids,
            completed_ids = excluded.completed_ids,
            alive_ids = excluded.alive_ids,
            rejected_ids = excluded.rejected_ids,
            reasons_text = excluded.reasons_text,
            rescued_chains = excluded.rescued_chains,
            updated_at = excluded.updated_at
    )";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, kSql, -1, &stmt, nullptr) != SQLITE_OK) return false;

    const std::string targets = SerializeIntList(record.targetIds);
    const std::string completed = SerializeIntList(record.completedIds);
    const std::string alive = SerializeIntList(record.aliveIds);
    const std::string rejected = SerializeIntList(record.rejectedIds);
    const std::string reasons = SerializeReasons(record.reasons);
    const std::string chains = SerializeChains(record.rescuedChains);

    sqlite3_bind_int(stmt, 1, record.groupId);
    sqlite3_bind_int(stmt, 2, record.planId);
    sqlite3_bind_text(stmt, 3, record.mode.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 4, record.stageIndex);
    sqlite3_bind_int(stmt, 5, record.totalStages);
    sqlite3_bind_text(stmt, 6, record.stageId.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 7, targets.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 8, completed.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 9, alive.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 10, rejected.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 11, reasons.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 12, chains.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 13, record.updatedAt);

    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool LoadTestCheckpoint(sqlite3* db, const int groupId, TestCheckpointRecord& out) {
    if (!db || groupId < 0) return false;
    static const char* kSql = R"(
        SELECT group_id, plan_id, mode, stage_index, total_stages, stage_id,
               target_ids, completed_ids, alive_ids, rejected_ids,
               reasons_text, rescued_chains, updated_at
        FROM test_checkpoints WHERE group_id = ?
    )";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, kSql, -1, &stmt, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_int(stmt, 1, groupId);
    bool found = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        out.groupId = sqlite3_column_int(stmt, 0);
        out.planId = sqlite3_column_int(stmt, 1);
        out.mode = columnText(stmt, 2);
        out.stageIndex = sqlite3_column_int(stmt, 3);
        out.totalStages = sqlite3_column_int(stmt, 4);
        out.stageId = columnText(stmt, 5);
        out.targetIds = ParseIntList(columnText(stmt, 6));
        out.completedIds = ParseIntList(columnText(stmt, 7));
        out.aliveIds = ParseIntList(columnText(stmt, 8));
        out.rejectedIds = ParseIntList(columnText(stmt, 9));
        out.reasons = ParseReasons(columnText(stmt, 10));
        out.rescuedChains = ParseChains(columnText(stmt, 11));
        out.updatedAt = sqlite3_column_int64(stmt, 12);
        found = true;
    }
    sqlite3_finalize(stmt);
    return found;
}

std::vector<TestCheckpointRecord> ListAllTestCheckpoints(sqlite3* db) {
    std::vector<TestCheckpointRecord> list;
    if (!db) return list;
    static const char* kSql = R"(
        SELECT group_id, plan_id, mode, stage_index, total_stages, stage_id,
               target_ids, completed_ids, alive_ids, rejected_ids,
               reasons_text, rescued_chains, updated_at
        FROM test_checkpoints ORDER BY updated_at ASC
    )";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, kSql, -1, &stmt, nullptr) != SQLITE_OK) return list;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        TestCheckpointRecord rec;
        rec.groupId = sqlite3_column_int(stmt, 0);
        rec.planId = sqlite3_column_int(stmt, 1);
        rec.mode = columnText(stmt, 2);
        rec.stageIndex = sqlite3_column_int(stmt, 3);
        rec.totalStages = sqlite3_column_int(stmt, 4);
        rec.stageId = columnText(stmt, 5);
        rec.targetIds = ParseIntList(columnText(stmt, 6));
        rec.completedIds = ParseIntList(columnText(stmt, 7));
        rec.aliveIds = ParseIntList(columnText(stmt, 8));
        rec.rejectedIds = ParseIntList(columnText(stmt, 9));
        rec.reasons = ParseReasons(columnText(stmt, 10));
        rec.rescuedChains = ParseChains(columnText(stmt, 11));
        rec.updatedAt = sqlite3_column_int64(stmt, 12);
        list.push_back(std::move(rec));
    }
    sqlite3_finalize(stmt);
    return list;
}

bool DeleteTestCheckpoint(sqlite3* db, const int groupId) {
    if (!db) return false;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, "DELETE FROM test_checkpoints WHERE group_id = ?", -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_int(stmt, 1, groupId);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    return ok;
}

bool DeleteAllTestCheckpoints(sqlite3* db) {
    if (!db) return false;
    return sqlite3_exec(db, "DELETE FROM test_checkpoints", nullptr, nullptr, nullptr) == SQLITE_OK;
}

} // namespace Configs
