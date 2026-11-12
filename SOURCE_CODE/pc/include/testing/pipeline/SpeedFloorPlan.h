#pragma once

// v2: pipeline v2, the speed floor — which directions a run has to measure.
//
// Split out of the stage so the rule can be tested without a database, a core or
// a network: it is the rule that was wrong. The stage used to pick a plain
// download whenever the plan's mode was `simple` and then drop the upload floor
// with a note, so a server that carried 90 Mbps down and nothing up passed a plan
// that asked for both directions. A floor is only ever satisfied by a
// measurement, so a floor decides the mode here, not the other way round.
//
// Plain C++ rather than Qt types, for the same reason as ChainPicker: the rule is
// pure, and a test for it then needs nothing but a compiler.

namespace Configs {
    // What the run has to measure. Mapped onto the core's TestConfig by the stage.
    enum class SpeedFloorMode {
        SimpleDownload,             // a plain download from the speed-test URL
        SpeedtestDownload,          // speedtest.net, download only
        SpeedtestUpload,            // speedtest.net, upload only
        SpeedtestDownloadAndUpload, // speedtest.net, both
    };

    struct SpeedFloorPlan {
        SpeedFloorMode mode = SpeedFloorMode::SimpleDownload;
        // The plan asked for a plain download but an upload floor was set, so the
        // run was raised to speedtest.net. Reported in the stage's note, because
        // it is both a change to what the plan asked for and to how long it takes.
        bool escalatedForUpload = false;
        bool measuresDownload = true;
        bool measuresUpload = false;
    };

    // `planWantsSpeedtest` is the plan's stored mode: false for the default plain
    // download, true for speedtest.net.
    SpeedFloorPlan PlanSpeedFloor(int minDlMbps, int minUlMbps, bool planWantsSpeedtest);
} // namespace Configs
