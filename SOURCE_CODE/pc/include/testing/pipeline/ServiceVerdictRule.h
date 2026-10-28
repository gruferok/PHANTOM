#pragma once

#include "include/testing/ServiceVerdict.h"

#include <string_view>

namespace Configs {
    // What the service-check stage does with one driver outcome, as a rule on
    // plain data (verdict string, and whether the plan rejects unreachable
    // servers) so it can be built and tested without Qt. The stage translates
    // the decision into counters, reasons and report lines; nothing about the
    // survival semantics is decided there.
    enum class ServiceOutcomeDecision {
        // The service refused the region this server exits from. The one
        // verdict that rejects unconditionally.
        RejectRegionBlocked,

        // The request through this server never completed, and the plan says
        // that is grounds for rejection.
        RejectUnreachable,

        // The check's rules (or its default verdict) said ok. Survives as
        // passed.
        KeepPassed,

        // The request through this server never completed and the plan keeps
        // such servers: the service may merely be down or slow. Survives as
        // undecided.
        KeepUnreachableUndecided,

        // Answered but no rule recognised the answer, this side never managed
        // to ask, or the verdict string is one the stage has no branch for.
        // Survives as undecided.
        KeepUndecided,
    };

    // The survival rule of the service-check stage (see ServiceCheckStage.cpp):
    //
    //   * RegionBlocked rejects: the service said so through that server.
    //   * Unreachable is the only other verdict that is evidence against the
    //     server - and even it only rejects when the plan asks for it, because
    //     "unreachable" is ambiguous: the service may be down, not the server.
    //   * Everything else answered, which makes the check's rules and default
    //     verdict the authority on what the answer means - never the HTTP
    //     status on its own. A rule that says ok on a 4xx page is the check
    //     author's call; a status no rule recognised is Unknown, not a failure.
    //   * Ok and Unknown both survive: a check that recognised nothing has
    //     proved nothing, and proving nothing is not grounds to throw a server
    //     away. That includes the driver's "could not ask" outcomes, whose
    //     error field says why nothing was asked and is never evidence against
    //     the server.
    ServiceOutcomeDecision decideServiceOutcome(std::string_view verdict, bool rejectUnreachable);
} // namespace Configs
