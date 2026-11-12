// v2: chain editor — the auto-pick's ordering rules.
//
// A plain executable rather than a Qt Test one, because the rules under test are
// plain C++: this way the test builds and runs anywhere, including a machine
// without Qt, which is exactly where the ordering is easiest to get wrong.

#include "include/testing/ChainPicker.h"

#include <cstdio>
#include <string>
#include <vector>

using ChainPicker::Candidate;
using ChainPicker::orderCandidates;
using ChainPicker::Tier;
using ChainPicker::tierOf;

namespace {
    int failures = 0;

    void check(const bool condition, const char *expression, const int line) {
        if (condition) return;
        std::fprintf(stderr, "ChainPickerTest.cpp:%d: %s\n", line, expression);
        ++failures;
    }

    Candidate make(const int id, const std::string &identity = {}) {
        Candidate candidate;
        candidate.profileID = id;
        candidate.identity = identity.empty() ? "id-" + std::to_string(id) : identity;
        return candidate;
    }

    void checkOrder(const std::vector<int> &actual, const std::vector<int> &expected,
                    const char *expression, const int line) {
        if (actual == expected) return;
        std::fprintf(stderr, "ChainPickerTest.cpp:%d: %s -> [", line, expression);
        for (const int id : actual) std::fprintf(stderr, "%d ", id);
        std::fprintf(stderr, "]\n");
        ++failures;
    }

    void tierFollowsWhatWasMeasured() {
        auto candidate = make(1);
        check(tierOf(candidate) == Tier::Untried, "tierOf(test)", __LINE__);

        candidate.latencyMs = 120;
        check(tierOf(candidate) == Tier::Measured, "tierOf(test)", __LINE__);

        candidate.directMarkerPassed = true;
        check(tierOf(candidate) == Tier::AnswersDirectly, "tierOf(test)", __LINE__);

        candidate.chainMarkerPassed = true;
        check(tierOf(candidate) == Tier::ProvenInChain, "tierOf(test)", __LINE__);
    }

    void knownGoodChainGoesFirst() {
        auto proven = make(4);
        proven.chainMarkerPassed = true;
        proven.latencyMs = 300;
        auto answers = make(3);
        answers.directMarkerPassed = true;
        answers.latencyMs = 40;
        auto measured = make(2);
        measured.latencyMs = 20;
        auto untried = make(1);

        // Deliberately out of order, and the fastest row is not the first pick: a
        // row that already carried a chain beats a fast row nobody has tried.
        checkOrder(orderCandidates({untried, measured, answers, proven}), {4, 3, 2, 1},
                   "chain first, then ping, then measured, then untried", __LINE__);
    }

    void fasterFirstWithinATier() {
        auto slow = make(1);
        slow.latencyMs = 300;
        auto fast = make(2);
        fast.latencyMs = 30;
        auto never = make(3);

        checkOrder(orderCandidates({slow, never, fast}), {2, 1, 3}, "faster first, unmeasured last",
                   __LINE__);
    }

    void downloadBreaksALatencyTie() {
        auto slowRate = make(1);
        slowRate.latencyMs = 50;
        slowRate.dlBps = 1000000;
        auto fastRate = make(2);
        fastRate.latencyMs = 50;
        fastRate.dlBps = 9000000;

        checkOrder(orderCandidates({slowRate, fastRate}), {2, 1}, "more download first", __LINE__);
    }

    void aHopAlreadyInTheChainIsNeverTriedAgain() {
        auto present = make(1);
        present.alreadyInChain = true;
        auto fresh = make(2);

        checkOrder(orderCandidates({present, fresh}), {2}, "a hop already in the chain is dropped",
                   __LINE__);
        check(orderCandidates({present}).empty(), "nothing usable left means an empty answer",
              __LINE__);
    }

    void oneServerCannotBecomeTwoHops() {
        // The same server under two names: the better-ranked one survives, the
        // other is dropped even though its profile id differs.
        auto proven = make(10, "same-server");
        proven.chainMarkerPassed = true;
        auto plain = make(11, "same-server");
        plain.latencyMs = 10;

        checkOrder(orderCandidates({plain, proven}), {10}, "one server is one hop", __LINE__);

        // An identity that could not be derived is not evidence of a repeat.
        auto unknownA = make(20);
        auto unknownB = make(21);
        unknownA.identity.clear();
        unknownB.identity.clear();
        checkOrder(orderCandidates({unknownA, unknownB}), {20, 21}, "an empty identity never collapses",
                   __LINE__);
    }

    void kindsThatCannotBeAHopAreDropped() {
        auto nestedChain = make(1);
        nestedChain.usable = false;
        auto selector = make(2);
        selector.usable = false;
        auto server = make(3);
        server.latencyMs = 80;

        checkOrder(orderCandidates({nestedChain, selector, server}), {3}, "only real servers", __LINE__);
    }

    void theAttemptLimitCapsTheOrder() {
        std::vector<Candidate> candidates;
        for (int id = 1; id <= 5; id++) {
            auto candidate = make(id);
            candidate.latencyMs = 100 * (6 - id); // 500..100: id 5 is the fastest
            candidates.push_back(candidate);
        }

        checkOrder(orderCandidates(candidates, 2), {5, 4}, "the cap keeps the best", __LINE__);
        check(orderCandidates(candidates, 0).size() == 5, "a zero limit means no cap", __LINE__);
        check(orderCandidates(candidates, 10).size() == 5, "a limit above the count keeps all",
              __LINE__);
    }

    void tiesAreBrokenById() {
        const auto a = make(7);
        const auto b = make(3);
        checkOrder(orderCandidates({a, b}), {3, 7}, "ties are stable", __LINE__);
        checkOrder(orderCandidates({b, a}), {3, 7}, "order of input does not matter", __LINE__);
    }
} // namespace

int main() {
    tierFollowsWhatWasMeasured();
    knownGoodChainGoesFirst();
    fasterFirstWithinATier();
    downloadBreaksALatencyTie();
    aHopAlreadyInTheChainIsNeverTriedAgain();
    oneServerCannotBecomeTwoHops();
    kindsThatCannotBeAHopAreDropped();
    theAttemptLimitCapsTheOrder();
    tiesAreBrokenById();

    if (failures != 0) {
        std::fprintf(stderr, "ChainPickerTest: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("ChainPickerTest: all checks passed\n");
    return 0;
}
