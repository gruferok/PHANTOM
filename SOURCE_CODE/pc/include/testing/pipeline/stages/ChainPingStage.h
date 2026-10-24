#pragma once

#include "include/testing/pipeline/Stage.h"

namespace Configs {
    // Retries servers a direct probe gave up on, routing them through the
    // subscription's reference server. A server that answers this way is alive
    // and merely unreachable from here, which is worth a chain rather than the
    // bin - and the chain it needs is built and kept as the stage's output.
    class ChainPingStage final : public Stage {
    public:
        [[nodiscard]] QString id() const override { return "chain_ping"; }
        [[nodiscard]] QString displayName() const override;
        [[nodiscard]] bool operatesOnRejected() const override { return true; }
        [[nodiscard]] StageResult run(const StageContext& ctx, const QList<int>& candidates) override;
    };
} // namespace Configs
