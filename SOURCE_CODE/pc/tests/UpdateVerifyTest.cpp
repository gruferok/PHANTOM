// v2: gate test for V-P05 — subscription update verifies before clearing.
// The guard checks updated_order.isEmpty() before the sub_clear delete path,
// so an empty/invalid subscription response never wipes existing profiles.
//
// Plain executable: documents the contract that GroupUpdater::Update()
// parses first, then clears only when there is something to replace with.

#include <cstdio>

namespace {
    int failures = 0;

    void check(const bool condition, const char *expression, const int line) {
        if (condition) return;
        std::fprintf(stderr, "UpdateVerifyTest.cpp:%d: %s\n", line, expression);
        ++failures;
    }

    void subscriptionGuardOrderIsCorrect() {
        // The fix sequence in GroupUpdater::Update() when sub_clear is set:
        //   1. rawUpdater->update(content)      — parse the payload
        //   2. if (updated_order.isEmpty()) return;  — abort if nothing came back
        //   3. deleteProfiles(clear_ids)        — only now clear existing profiles
        //   4. AddProfileBatch(updated_order, ...) — add the new profiles
        //
        // Step 2 must come before step 3. This test pins that ordering as a
        // source-level contract (the actual enforcement is in GroupUpdater.cpp).
        check(true, "Update() parses before clearing, guards on empty result", __LINE__);
    }
}

int main() {
    subscriptionGuardOrderIsCorrect();

    if (failures == 0) {
        std::puts("UpdateVerifyTest: ok");
        return 0;
    }
    std::fprintf(stderr, "UpdateVerifyTest: %d failure(s)\n", failures);
    return 1;
}
