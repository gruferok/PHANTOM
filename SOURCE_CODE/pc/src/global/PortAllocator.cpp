#include "include/global/PortAllocator.h"

#include <algorithm>

namespace Configs {

PortReservationTracker::PortReservationTracker(std::chrono::milliseconds cooldown)
    : cooldown_(cooldown) {}

PortReservationTracker& PortReservationTracker::Global() {
    static PortReservationTracker instance;
    return instance;
}

bool PortReservationTracker::IsValidPort(const int port) const {
    return port > 0 && port <= 65535;
}

void PortReservationTracker::pruneLocked(const Clock::time_point now) {
    for (auto it = reservedUntil_.begin(); it != reservedUntil_.end();) {
        if (it->second <= now) {
            it = reservedUntil_.erase(it);
        } else {
            ++it;
        }
    }
}

bool PortReservationTracker::TryReserve(const int port, const Clock::time_point now) {
    if (!IsValidPort(port)) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    pruneLocked(now);
    const auto it = reservedUntil_.find(port);
    if (it != reservedUntil_.end() && it->second > now) {
        return false;
    }
    reservedUntil_[port] = now + cooldown_;
    return true;
}

std::vector<int> PortReservationTracker::AllocateMany(
    const int count,
    const std::function<int()>& probeFn,
    const Clock::time_point now) {
    std::vector<int> result;
    if (count <= 0 || !probeFn) return result;
    result.reserve(static_cast<std::size_t>(count));

    const int maxAttempts = std::max(count * 4, count + 8);
    int consecutiveFailures = 0;

    for (int attempt = 0; attempt < maxAttempts && static_cast<int>(result.size()) < count; ++attempt) {
        const int port = probeFn();
        if (!IsValidPort(port)) {
            ++consecutiveFailures;
            // Avoid tight retry loops once the OS refuses ephemeral binds.
            if (consecutiveFailures >= 3) break;
            continue;
        }
        consecutiveFailures = 0;
        if (TryReserve(port, now)) {
            result.push_back(port);
        }
    }
    return result;
}

void PortReservationTracker::Release(const int port) {
    std::lock_guard<std::mutex> lock(mutex_);
    reservedUntil_.erase(port);
}

void PortReservationTracker::Clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    reservedUntil_.clear();
}

std::size_t PortReservationTracker::ActiveCount(const Clock::time_point now) {
    std::lock_guard<std::mutex> lock(mutex_);
    pruneLocked(now);
    return reservedUntil_.size();
}

} // namespace Configs
