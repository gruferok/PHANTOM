#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Configs {

struct MarkerSnapshot {
    std::string stageId;
    std::string displayName;
    bool passed = false;
    std::string reason;
};

struct MarkerFilterInput {
    int latencyMs = 0;
    std::int64_t dlBps = 0;
    std::int64_t ulBps = 0;
    std::string country;
    std::string displayTestResult;
    std::vector<MarkerSnapshot> markers;
};

// Multi-criteria filter expression over latency, speeds, country and pipeline markers.
// Supported space/comma-separated AND tokens:
//   pass / ok / alive
//   fail / dead
//   untested
//   allpass / compliant
//   latency<250, latency<=150, ping<200, ping>100
//   dl>=10, speed>=5, ul>=2 (Mbps)
//   markers>=2, markers=3
//   stage:pass, stage:fail (substring match on stageId or displayName)
//   country:US
//   <plain text> (matches country, displayTestResult, or any marker id/name/reason)
bool MatchesMarkerFilter(const MarkerFilterInput& input, const std::string& rawQuery);

// Compares two profiles by overall pipeline compliance:
//   1) Any marker/measurement present beats none
//   2) Higher pass ratio (passed / total)
//   3) Higher passed marker count
//   4) Lower positive latency (ms)
//   5) Higher download speed (bps)
// Returns < 0 if A precedes B, > 0 if B precedes A, 0 if tied.
int CompareCompliance(
    int aLatencyMs, std::int64_t aDlBps, const std::vector<MarkerSnapshot>& aMarkers,
    int bLatencyMs, std::int64_t bDlBps, const std::vector<MarkerSnapshot>& bMarkers,
    bool descending);

} // namespace Configs
