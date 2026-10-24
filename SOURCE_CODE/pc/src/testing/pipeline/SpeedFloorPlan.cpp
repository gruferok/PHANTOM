// v2: pipeline v2, the speed floor — which directions a run has to measure.

#include "include/testing/pipeline/SpeedFloorPlan.h"

namespace Configs {
    SpeedFloorPlan PlanSpeedFloor(const int minDlMbps, const int minUlMbps,
                                  const bool planWantsSpeedtest) {
        SpeedFloorPlan plan;

        // Upload is measured only by the speedtest.net runs, so an upload floor
        // decides the mode whatever the plan says. The escalation is reported, not
        // silent: it changes how long the stage takes and which endpoint it uses.
        const bool wantUpload = minUlMbps > 0;
        plan.escalatedForUpload = wantUpload && !planWantsSpeedtest;

        if (wantUpload) {
            // Only the directions a floor asks about: an upload run nobody set a
            // floor for is time spent measuring something no rule will read.
            plan.mode = minDlMbps > 0 ? SpeedFloorMode::SpeedtestDownloadAndUpload
                                      : SpeedFloorMode::SpeedtestUpload;
        } else if (planWantsSpeedtest) {
            plan.mode = SpeedFloorMode::SpeedtestDownload;
        } else {
            plan.mode = SpeedFloorMode::SimpleDownload;
        }

        plan.measuresDownload = plan.mode != SpeedFloorMode::SpeedtestUpload;
        plan.measuresUpload = plan.mode == SpeedFloorMode::SpeedtestDownloadAndUpload ||
                              plan.mode == SpeedFloorMode::SpeedtestUpload;
        return plan;
    }
} // namespace Configs
