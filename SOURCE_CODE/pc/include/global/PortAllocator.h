#pragma once

#include <chrono>
#include <functional>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace Configs {

// Tracks locally probed ephemeral ports across consecutive allocation bursts
// with a short cooldown window so rapid Bind/Close/Rebind sequences do not hand
// the same loopback port to two bridges or trigger OS TIME_WAIT port reuse
// storms.
class PortReservationTracker {
public:
    using Clock = std::chrono::steady_clock;

    explicit PortReservationTracker(std::chrono::milliseconds cooldown = std::chrono::milliseconds(15000));

    static PortReservationTracker& Global();

    [[nodiscard]] bool IsValidPort(int port) const;

    // Reserves `port` if valid and not currently in its cooldown window.
    bool TryReserve(int port, Clock::time_point now = Clock::now());

    // Allocates up to `count` distinct valid ports by invoking `probeFn`.
    // Each call to `probeFn` returns a newly bound-and-held port (>0) or <=0
    // on failure. If `probeFn` yields a port currently under cooldown or a
    // duplicate, it retries within a bounded budget without emitting noisy logs.
    // Returns the unique reserved ports (fewer than `count` if OS probing failed).
    std::vector<int> AllocateMany(
        int count,
        const std::function<int()>& probeFn,
        Clock::time_point now = Clock::now());

    void Release(int port);
    void Clear();
    std::size_t ActiveCount(Clock::time_point now = Clock::now());

private:
    void pruneLocked(Clock::time_point now);

    std::chrono::milliseconds cooldown_;
    mutable std::mutex mutex_;
    std::unordered_map<int, Clock::time_point> reservedUntil_;
};

} // namespace Configs
