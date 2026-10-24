#pragma once

// v2: pipeline v2, the speed floor.

#include "include/testing/pipeline/Stage.h"

namespace Configs {
    // Measures throughput and drops whatever cannot carry a chosen minimum.
    //
    // The expensive stage, by a wide margin: a speed test saturates the link, so
    // TestRunner runs it one profile at a time and a hundred candidates at five
    // seconds each is over eight minutes. Off by default, last in the shipped
    // order, and it carries a candidate limit of its own - the note it writes says
    // what enabling it costs before it costs it.
    class MinSpeedStage final : public Stage {
    public:
        [[nodiscard]] QString id() const override { return "min_speed"; }
        [[nodiscard]] QString displayName() const override;
        [[nodiscard]] StageResult run(const StageContext& ctx, const QList<int>& candidates) override;
    };
} // namespace Configs
