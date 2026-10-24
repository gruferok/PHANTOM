#pragma once

#include "include/testing/pipeline/Stage.h"

namespace Configs {
    // Probes every candidate directly and drops whatever does not answer.
    class DirectPingStage final : public Stage {
    public:
        [[nodiscard]] QString id() const override { return "direct_ping"; }
        [[nodiscard]] QString displayName() const override;
        [[nodiscard]] StageResult run(const StageContext& ctx, const QList<int>& candidates) override;
    };

    // Drops whatever answered too slowly. Reads the measurement the ping stage
    // already wrote rather than probing again.
    class MaxLatencyStage final : public Stage {
    public:
        [[nodiscard]] QString id() const override { return "max_latency"; }
        [[nodiscard]] QString displayName() const override;
        [[nodiscard]] StageResult run(const StageContext& ctx, const QList<int>& candidates) override;
    };
} // namespace Configs
