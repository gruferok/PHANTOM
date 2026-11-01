#include "include/testing/pipeline/ServiceVerdictRule.h"

namespace Configs {
    ServiceOutcomeDecision decideServiceOutcome(std::string_view verdict, bool rejectUnreachable) {
        if (verdict == Verdict::RegionBlocked) return ServiceOutcomeDecision::RejectRegionBlocked;

        if (verdict == Verdict::Unreachable) {
            return rejectUnreachable ? ServiceOutcomeDecision::RejectUnreachable
                                     : ServiceOutcomeDecision::KeepUnreachableUndecided;
        }

        if (verdict == Verdict::Ok) return ServiceOutcomeDecision::KeepPassed;

        // Unknown, or a verdict string with no branch in the rule: decided
        // nothing, survives as undecided.
        return ServiceOutcomeDecision::KeepUndecided;
    }
} // namespace Configs
