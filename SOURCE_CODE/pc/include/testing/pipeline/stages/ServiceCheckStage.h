#pragma once

#include "include/testing/pipeline/Stage.h"

namespace Configs {
    // Runs the plan's chosen service checks and drops servers the service
    // refuses on regional grounds. This is the stage behind "don't hand me a
    // server that opens AI Studio on an unsupported-region page".
    class ServiceCheckStage final : public Stage {
    public:
        [[nodiscard]] QString id() const override { return "service_check"; }
        [[nodiscard]] QString displayName() const override;
        [[nodiscard]] StageResult run(const StageContext& ctx, const QList<int>& candidates) override;
    };
} // namespace Configs
