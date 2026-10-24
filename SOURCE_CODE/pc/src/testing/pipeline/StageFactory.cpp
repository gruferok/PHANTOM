#include "include/testing/pipeline/Stage.h"

#include "include/testing/pipeline/stages/ChainPingStage.h"
#include "include/testing/pipeline/stages/LatencyStages.h"
#include "include/testing/pipeline/stages/ServiceCheckStage.h"
#include "include/testing/pipeline/stages/SpeedStages.h"

namespace Configs {
    // The only place that maps a plan's stage type onto an implementation.
    // Adding a stage means adding a class and one line here; nothing else in
    // the pipeline learns the new name.
    std::unique_ptr<Stage> MakeStage(const QString& type) {
        if (type == "direct_ping") return std::make_unique<DirectPingStage>();
        if (type == "chain_ping") return std::make_unique<ChainPingStage>();
        if (type == "max_latency") return std::make_unique<MaxLatencyStage>();
        if (type == "service_check") return std::make_unique<ServiceCheckStage>();
        // v2: pipeline v2
        if (type == "min_speed") return std::make_unique<MinSpeedStage>();
        // Unknown types are not an error: a plan may come from a newer build,
        // and the runner reports the skip rather than abandoning the run.
        return nullptr;
    }
} // namespace Configs
