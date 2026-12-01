#include "include/testing/SchedulePolicy.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace Configs {

bool ParseHHMM(const std::string& hhmm, int& outHour, int& outMinute) {
    if (hhmm.size() != 5 || hhmm[2] != ':') return false;
    for (int i : {0, 1, 3, 4}) {
        if (!std::isdigit(static_cast<unsigned char>(hhmm[i]))) return false;
    }
    const int h = std::stoi(hhmm.substr(0, 2));
    const int m = std::stoi(hhmm.substr(3, 2));
    if (h < 0 || h > 23 || m < 0 || m > 59) return false;
    outHour = h;
    outMinute = m;
    return true;
}

bool IsScheduleDue(
    const int everyMinutes,
    const std::string& dailyAtHHMM,
    const std::int64_t lastEpochSec,
    const std::int64_t nowEpochSec,
    const int localHour,
    const int localMinute,
    const int lastLocalYear,
    const int lastLocalMonth,
    const int lastLocalDay,
    const int nowLocalYear,
    const int nowLocalMonth,
    const int nowLocalDay) {
    if (!dailyAtHHMM.empty()) {
        int targetH = 0;
        int targetM = 0;
        if (!ParseHHMM(dailyAtHHMM, targetH, targetM)) return false;
        if (localHour < targetH || (localHour == targetH && localMinute < targetM)) {
            return false;
        }
        if (lastEpochSec <= 0) return true;
        if (lastLocalYear != nowLocalYear) return lastLocalYear < nowLocalYear;
        if (lastLocalMonth != nowLocalMonth) return lastLocalMonth < nowLocalMonth;
        return lastLocalDay < nowLocalDay;
    }

    if (everyMinutes <= 0) return false;
    if (lastEpochSec <= 0) return true;
    return (nowEpochSec - lastEpochSec) >= static_cast<std::int64_t>(everyMinutes) * 60;
}

void ScheduledTaskQueue::MarkPoolPending() {
    std::lock_guard<std::mutex> lock(mutex_);
    poolPending_ = true;
}

void ScheduledTaskQueue::MarkRecheckPending(const int groupId) {
    if (groupId < 0) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (std::find(recheckQueue_.begin(), recheckQueue_.end(), groupId) == recheckQueue_.end()) {
        recheckQueue_.push_back(groupId);
    }
}

void ScheduledTaskQueue::MarkSubscriptionPending(const int groupId) {
    if (groupId < 0) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (std::find(subscriptionQueue_.begin(), subscriptionQueue_.end(), groupId) == subscriptionQueue_.end()) {
        subscriptionQueue_.push_back(groupId);
    }
}

bool ScheduledTaskQueue::HasPending() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return poolPending_ || !recheckQueue_.empty() || !subscriptionQueue_.empty();
}

std::size_t ScheduledTaskQueue::Size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return (poolPending_ ? 1U : 0U) + recheckQueue_.size() + subscriptionQueue_.size();
}

ScheduledTask ScheduledTaskQueue::TakeNext() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (poolPending_) {
        poolPending_ = false;
        return {ScheduledTaskKind::PoolUpdate, -1};
    }
    if (!recheckQueue_.empty()) {
        const int gid = recheckQueue_.front();
        recheckQueue_.pop_front();
        return {ScheduledTaskKind::GroupRecheck, gid};
    }
    if (!subscriptionQueue_.empty()) {
        const int gid = subscriptionQueue_.front();
        subscriptionQueue_.pop_front();
        return {ScheduledTaskKind::SubscriptionUpdate, gid};
    }
    return {};
}

void ScheduledTaskQueue::Clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    poolPending_ = false;
    recheckQueue_.clear();
    subscriptionQueue_.clear();
}

} // namespace Configs
