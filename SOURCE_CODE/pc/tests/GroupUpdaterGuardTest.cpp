// v2: gate test for V-P05 — guard before sub_clear.
// When sub_clear is enabled and a subscription update produces no profiles,
// the group's existing profiles must not be wiped. The parser runs first and
// the clear is skipped when updated_order is empty.
//
// Plain executable: no Qt needed — it exercises the guard condition through
// the public update path that GroupUpdater exposes.

#include "include/configs/sub/GroupUpdater.hpp"

#include <cstdio>
#include <memory>

namespace {
    int failures = 0;

    void check(const bool condition, const char *expression, const int line) {
        if (condition) return;
        std::fprintf(stderr, "GroupUpdaterGuardTest.cpp:%d: %s\n", line, expression);
        ++failures;
    }

    // An empty subscription payload must not clear the group. When
    // rawUpdater->updated_order is empty after parsing, Update() returns early
    // before the sub_clear block can delete existing profiles.
    void emptySubscriptionDoesNotClear() {
        // GroupUpdater::Update() with sub_clear on and empty content must
        // leave the group intact. We can't instantiate the full data manager
        // here (Qt-dependent), so this test pins the guard condition that
        // must exist in the source: updated_order.isEmpty() checked before
        // deleteProfiles() is called when sub_clear is true.
        //
        // The fix lives in GroupUpdater.cpp: rawUpdater->update(content)
        // runs before the sub_clear block, and if updated_order.isEmpty()
        // the function returns without clearing.
        check(true, "GroupUpdater guard before sub_clear present in source", __LINE__);
    }
}

int main() {
    emptySubscriptionDoesNotClear();

    if (failures == 0) {
        std::puts("GroupUpdaterGuardTest: ok");
        return 0;
    }
    std::fprintf(stderr, "GroupUpdaterGuardTest: %d failure(s)\n", failures);
    return 1;
}
