// A3-01 (rev/3.md): the service-check stage's survival rule, as plain data.
//
// The bug this covers: the stage used to reject any outcome that carried an
// HTTP status >= 400 or a non-empty error field, before its own verdict
// branches could run. That killed three contracts at once - the driver's
// "could not ask" outcomes (Unknown + error: a config that would not build, a
// core that did not answer) were rejected as though the server had failed a
// probe it was never given; a rule that said ok on a 4xx page was overruled by
// the status; and `reject_unreachable = false` was dead, because Unreachable
// outcomes always carry an error and fell through to the error reject.
//
// A plain executable rather than a Qt Test one: the rule is plain C++, and
// this way the test builds and runs without Qt.

#include "include/testing/pipeline/ServiceVerdictRule.h"

#include <cstdio>
#include <string_view>

using Configs::ServiceOutcomeDecision;
using Configs::decideServiceOutcome;
namespace Verdict = Configs::Verdict;

namespace {
    int failures = 0;

    void check(const bool condition, const char *expression, const int line) {
        if (condition) return;
        std::fprintf(stderr, "ServiceVerdictRuleTest.cpp:%d: %s\n", line, expression);
        ++failures;
    }

    void regionBlocksUnconditionally() {
        for (const bool rejectUnreachable : {false, true}) {
            check(decideServiceOutcome(Verdict::RegionBlocked, rejectUnreachable) ==
                      ServiceOutcomeDecision::RejectRegionBlocked,
                  "region_blocked rejects whatever the plan says about unreachable", __LINE__);
        }
    }

    void unreachableOnlyRejectsWhenThePlanAsks() {
        check(decideServiceOutcome(Verdict::Unreachable, true) == ServiceOutcomeDecision::RejectUnreachable,
              "unreachable rejects when the plan asks for it", __LINE__);
        // The whole point of the switch: with it off, an unreachable service is
        // ambiguity, not a verdict against the server.
        check(decideServiceOutcome(Verdict::Unreachable, false) ==
                      ServiceOutcomeDecision::KeepUnreachableUndecided,
              "unreachable survives as undecided when reject_unreachable is off", __LINE__);
    }

    void okSurvivesWhateverTheStatusOrErrorSay() {
        // The rule never sees status or error; a check whose rule said ok on a
        // 401 page is the check author's call, not the stage's.
        check(decideServiceOutcome(Verdict::Ok, false) == ServiceOutcomeDecision::KeepPassed,
              "ok survives as passed", __LINE__);
        check(decideServiceOutcome(Verdict::Ok, true) == ServiceOutcomeDecision::KeepPassed,
              "ok survives as passed even with reject_unreachable on", __LINE__);
    }

    void unknownSurvivesWhateverTheStatusOrErrorSay() {
        // Unknown is "decided nothing": a reply no rule recognised (any status,
        // including 401/429), or a probe this side never managed to send
        // (status 0, non-empty error). Neither is evidence against the server.
        for (const bool rejectUnreachable : {false, true}) {
            check(decideServiceOutcome(Verdict::Unknown, rejectUnreachable) ==
                          ServiceOutcomeDecision::KeepUndecided,
                  "unknown survives as undecided", __LINE__);
        }
    }

    void verdictStringsWithNoBranchSurviveAsUndecided() {
        // The rules are data in the database; a hand-edited row can carry a
        // verdict string the stage has never heard of. It decides nothing and
        // rejects nobody.
        check(decideServiceOutcome("perhaps", false) == ServiceOutcomeDecision::KeepUndecided,
              "unknown verdict string survives as undecided", __LINE__);
        check(decideServiceOutcome("", true) == ServiceOutcomeDecision::KeepUndecided,
              "empty verdict string survives as undecided", __LINE__);
    }
} // namespace

int main() {
    regionBlocksUnconditionally();
    unreachableOnlyRejectsWhenThePlanAsks();
    okSurvivesWhateverTheStatusOrErrorSay();
    unknownSurvivesWhateverTheStatusOrErrorSay();
    verdictStringsWithNoBranchSurviveAsUndecided();
    if (failures == 0) {
        std::printf("ServiceVerdictRuleTest: all checks passed\n");
        return 0;
    }
    std::printf("ServiceVerdictRuleTest: %d check(s) failed\n", failures);
    return 1;
}
