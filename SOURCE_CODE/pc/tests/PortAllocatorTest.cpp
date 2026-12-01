#include "include/global/PortAllocator.h"

#include <cassert>
#include <iostream>
#include <vector>

using Configs::PortReservationTracker;

int main() {
    PortReservationTracker tracker(std::chrono::milliseconds(5000));
    const auto t0 = PortReservationTracker::Clock::time_point{};

    // Rejects invalid ports
    assert(!tracker.TryReserve(0, t0));
    assert(!tracker.TryReserve(-1, t0));
    assert(!tracker.TryReserve(65536, t0));

    // Duplicate port within cooldown is skipped until a distinct port is probed
    std::vector<int> sequence = {10001, 10001, 10002, 10003};
    std::size_t idx = 0;
    auto allocated = tracker.AllocateMany(3, [&] {
        return idx < sequence.size() ? sequence[idx++] : 0;
    }, t0);
    assert((allocated == std::vector<int>{10001, 10002, 10003}));

    // Consecutive burst cannot reuse 10001..10003 before cooldown expires
    std::vector<int> burst2 = {10001, 10002, 10004, 10005};
    idx = 0;
    auto allocated2 = tracker.AllocateMany(2, [&] {
        return idx < burst2.size() ? burst2[idx++] : 0;
    }, t0 + std::chrono::milliseconds(1000));
    assert((allocated2 == std::vector<int>{10004, 10005}));

    // After cooldown expires, ports may be reserved again
    assert(tracker.TryReserve(10001, t0 + std::chrono::milliseconds(6000)));

    // Failure short-circuit stops after 3 consecutive invalid probes (no storm)
    int calls = 0;
    auto partial = tracker.AllocateMany(10, [&] {
        ++calls;
        return calls == 1 ? 20001 : 0;
    }, t0 + std::chrono::milliseconds(6000));
    assert((partial == std::vector<int>{20001}));
    assert(calls == 4); // 1 success + 3 consecutive failures

    std::cout << "PortAllocatorTest passed\n";
    return 0;
}
