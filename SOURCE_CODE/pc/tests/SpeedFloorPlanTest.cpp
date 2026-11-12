// v2: pipeline v2 — the speed floor must measure every direction it judges.
//
// The bug this covers: a plan with both floors and the default ("simple") mode
// used to run a plain download and drop the upload floor, so a server that
// carried 90 Mbps down and nothing up passed it.
//
// A plain executable rather than a Qt Test one: the rule is plain C++, and this
// way the test builds and runs without Qt.

#include "include/testing/pipeline/SpeedFloorPlan.h"

#include <cstdio>
#include <initializer_list>

using Configs::PlanSpeedFloor;
using Configs::SpeedFloorMode;

namespace {
    int failures = 0;

    void check(const bool condition, const char *expression, const int line) {
        if (condition) return;
        std::fprintf(stderr, "SpeedFloorPlanTest.cpp:%d: %s\n", line, expression);
        ++failures;
    }

    void bothFloorsAlwaysMeasureBoth() {
        for (const bool speedtest : {false, true}) {
            const auto plan = PlanSpeedFloor(5, 2, speedtest);
            check(plan.mode == SpeedFloorMode::SpeedtestDownloadAndUpload,
                  "both floors mean speedtest.net, both directions", __LINE__);
            check(plan.measuresDownload, "download is measured", __LINE__);
            check(plan.measuresUpload, "upload is measured", __LINE__);
        }
    }

    void uploadOnlyFloorIsHonouredInSimpleMode() {
        const auto plan = PlanSpeedFloor(0, 2, false);
        check(plan.mode == SpeedFloorMode::SpeedtestUpload, "upload floor forces speedtest.net",
              __LINE__);
        check(plan.escalatedForUpload, "the escalation is reported", __LINE__);
        check(plan.measuresUpload, "upload is measured", __LINE__);
        // No download floor was set, so the run must not claim to have judged
        // download off a number it never measured.
        check(!plan.measuresDownload, "download is not measured", __LINE__);
    }

    void downloadOnlyKeepsTheModeThePlanAskedFor() {
        const auto simple = PlanSpeedFloor(5, 0, false);
        check(simple.mode == SpeedFloorMode::SimpleDownload, "simple stays simple", __LINE__);
        check(simple.measuresDownload, "download is measured", __LINE__);
        check(!simple.measuresUpload, "upload is not measured", __LINE__);
        check(!simple.escalatedForUpload, "nothing was escalated", __LINE__);

        const auto full = PlanSpeedFloor(5, 0, true);
        check(full.mode == SpeedFloorMode::SpeedtestDownload, "full means speedtest.net", __LINE__);
        check(full.measuresDownload, "download is measured", __LINE__);
        check(!full.measuresUpload, "upload nobody floored is not measured", __LINE__);
        check(!full.escalatedForUpload, "nothing was escalated", __LINE__);
    }

    void noFloorAsksForNothing() {
        // The stage returns before reaching this case, but the planner must not
        // claim to measure something nobody asked about.
        const auto plan = PlanSpeedFloor(0, 0, false);
        check(plan.mode == SpeedFloorMode::SimpleDownload, "no floor changes nothing", __LINE__);
        check(!plan.escalatedForUpload, "nothing was escalated", __LINE__);
    }
} // namespace

int main() {
    bothFloorsAlwaysMeasureBoth();
    uploadOnlyFloorIsHonouredInSimpleMode();
    downloadOnlyKeepsTheModeThePlanAskedFor();
    noFloorAsksForNothing();

    if (failures != 0) {
        std::fprintf(stderr, "SpeedFloorPlanTest: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("SpeedFloorPlanTest: all checks passed\n");
    return 0;
}
