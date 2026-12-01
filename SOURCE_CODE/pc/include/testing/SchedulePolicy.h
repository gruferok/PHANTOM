#pragma once

#include <cstdint>
#include <deque>
#include <mutex>
#include <string>

namespace Configs {

// Parses strict "HH:mm" (24-hour). Returns false on malformed strings.
bool ParseHHMM(const std::string& hhmm, int& outHour, int& outMinute);

// Unified due predicate shared by pool auto-update, per-subscription auto-update,
// and group pipeline recheck.
// If `dailyAtHHMM` is non-empty, runs once per local calendar day once clock reaches HH:mm.
// Otherwise runs every `everyMinutes` (> 0) minutes since `lastEpochSec`.
bool IsScheduleDue(
    int everyMinutes,
    const std::string& dailyAtHHMM,
    std::int64_t lastEpochSec,
    std::int64_t nowEpochSec,
    int localHour,
    int localMinute,
    int lastLocalYear,
    int lastLocalMonth,
    int lastLocalDay,
    int nowLocalYear,
    int nowLocalMonth,
    int nowLocalDay);

enum class ScheduledTaskKind {
    None = 0,
    PoolUpdate,
    GroupRecheck,
    SubscriptionUpdate,
};

struct ScheduledTask {
    ScheduledTaskKind kind = ScheduledTaskKind::None;
    int groupId = -1;
};

// Thread-safe deduplicating FIFO/priority queue for scheduled work that collides
// with an active core sweep (pool refresh, test runner, or pipeline).
class ScheduledTaskQueue {
public:
    void MarkPoolPending();
    void MarkRecheckPending(int groupId);
    void MarkSubscriptionPending(int groupId);

    [[nodiscard]] bool HasPending() const;
    [[nodiscard]] std::size_t Size() const;
    ScheduledTask TakeNext();
    void Clear();

private:
    mutable std::mutex mutex_;
    bool poolPending_ = false;
    std::deque<int> recheckQueue_;
    std::deque<int> subscriptionQueue_;
};

} // namespace Configs
