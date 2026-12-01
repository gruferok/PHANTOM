#include "include/testing/SchedulePolicy.h"

#include <cassert>
#include <iostream>

using namespace Configs;

int main() {
    int h = -1, m = -1;
    assert(ParseHHMM("09:30", h, m) && h == 9 && m == 30);
    assert(!ParseHHMM("24:00", h, m));
    assert(!ParseHHMM("9:30", h, m));

    // Daily schedule: before target time -> false; after target time same day -> false if already ran today
    assert(!IsScheduleDue(0, "14:00", 0, 1000, 13, 59, 0, 0, 0, 2026, 11, 30));
    assert(IsScheduleDue(0, "14:00", 0, 1000, 14, 00, 0, 0, 0, 2026, 11, 30));
    assert(!IsScheduleDue(0, "14:00", 500, 1000, 18, 00, 2026, 11, 30, 2026, 11, 30));
    assert(IsScheduleDue(0, "14:00", 500, 1000, 14, 05, 2026, 11, 29, 2026, 11, 30));

    // Interval schedule
    assert(!IsScheduleDue(0, "", 0, 1000, 10, 0, 0, 0, 0, 2026, 11, 30));
    assert(IsScheduleDue(60, "", 0, 1000, 10, 0, 0, 0, 0, 2026, 11, 30));
    assert(!IsScheduleDue(60, "", 1000, 4599, 10, 0, 0, 0, 0, 2026, 11, 30));
    assert(IsScheduleDue(60, "", 1000, 4600, 10, 0, 0, 0, 0, 2026, 11, 30));

    // ScheduledTaskQueue deduplicates & prioritizes Pool -> Recheck -> Subscription
    ScheduledTaskQueue q;
    q.MarkSubscriptionPending(10);
    q.MarkSubscriptionPending(10);
    q.MarkRecheckPending(4);
    q.MarkRecheckPending(4);
    q.MarkPoolPending();
    q.MarkPoolPending();
    assert(q.Size() == 3);

    auto t1 = q.TakeNext();
    assert(t1.kind == ScheduledTaskKind::PoolUpdate);
    auto t2 = q.TakeNext();
    assert(t2.kind == ScheduledTaskKind::GroupRecheck && t2.groupId == 4);
    auto t3 = q.TakeNext();
    assert(t3.kind == ScheduledTaskKind::SubscriptionUpdate && t3.groupId == 10);
    assert(!q.HasPending());

    std::cout << "SchedulePolicyTest passed\n";
    return 0;
}
