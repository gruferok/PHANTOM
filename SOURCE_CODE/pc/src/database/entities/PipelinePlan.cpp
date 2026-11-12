#include "include/database/entities/PipelinePlan.h"

namespace Configs {
    PipelinePlan PipelinePlan::Default(const QList<int>& serviceCheckIDs) {
        PipelinePlan plan;
        plan.name = "Default";

        PlanStage directPing;
        directPing.type = "direct_ping";
        // No parameters. The timeout and the number of probes in flight belong
        // to TestRunner, which takes both from the global settings; carrying
        // copies here made the plan look like it decided them.
        directPing.params = {};

        // Chained retry is on by default: its whole point is to rescue servers
        // a first pass would otherwise throw away, and it costs a probe only
        // for the ones that already failed.
        PlanStage chainPing;
        chainPing.type = "chain_ping";
        chainPing.params = {};

        // A ceiling nobody asked for would silently discard working servers, so
        // the stage exists and is off until a number is chosen.
        PlanStage maxLatency;
        maxLatency.type = "max_latency";
        maxLatency.enabled = false;
        maxLatency.params = {{"max_ms", 500}};

        // Off by default like the ceiling, but pointed at the probes it was
        // given: a stage that is switched on and then checks nothing is worse
        // than no stage at all, because the switch reads as a promise.
        QJsonArray checkIDs;
        for (const int checkID : serviceCheckIDs) {
            if (checkID >= 0) checkIDs.append(checkID);
        }
        PlanStage serviceCheck;
        serviceCheck.type = "service_check";
        serviceCheck.enabled = false;
        // Concurrency 0 means "use the global test setting". Named here so the
        // plan carries the knob even when it is left alone, which is what lets
        // the editor show it as a real setting rather than inventing one.
        serviceCheck.params = {{"check_ids", checkIDs},
                               {"reject_unreachable", false},
                               {"concurrency", 0}};

        // v2: the speed floor. The core now reports throughput as a number as
        // well as a string, so the stage can compare instead of guessing - but it
        // is the most expensive stage there is (sequential, one profile at a
        // time), so it ships off, with a download floor already filled in and a
        // candidate limit, and it sits before the service checks: ping, then
        // speed, then the services.
        PlanStage minSpeed;
        minSpeed.type = "min_speed";
        minSpeed.enabled = false;
        minSpeed.params = {{"min_dl_mbps", 5},
                           {"min_ul_mbps", 0},
                           {"mode", "simple"},
                           {"timeout_ms", 0},
                           {"max_candidates", 0}};

        plan.stages = {directPing, chainPing, maxLatency, minSpeed, serviceCheck};
        return plan;
    }
} // namespace Configs
