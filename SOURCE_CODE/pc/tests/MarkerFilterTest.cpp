#include "include/testing/MarkerFilter.h"

#include <cassert>
#include <iostream>

using namespace Configs;

int main() {
    MarkerFilterInput good;
    good.latencyMs = 95;
    good.dlBps = 2'500'000; // 20 Mbps
    good.ulBps = 625'000;   // 5 Mbps
    good.country = "DE";
    good.displayTestResult = "DE 95 ms ↓20 Mbps";
    good.markers = {
        {"direct_ping", "Direct ping", true, ""},
        {"speed_floor", "Speed floor", true, ""},
        {"service_check", "AI Studio", true, ""},
    };

    MarkerFilterInput partial;
    partial.latencyMs = 210;
    partial.dlBps = 500'000; // 4 Mbps
    partial.country = "US";
    partial.markers = {
        {"direct_ping", "Direct ping", true, ""},
        {"service_check", "AI Studio", false, "HTTP 403"},
    };

    MarkerFilterInput untested;

    assert(MatchesMarkerFilter(good, ""));
    assert(MatchesMarkerFilter(good, "allpass latency<150 dl>=15 DE"));
    assert(!MatchesMarkerFilter(partial, "allpass"));
    assert(MatchesMarkerFilter(partial, "direct_ping:pass service_check:fail ping<=250"));
    assert(MatchesMarkerFilter(partial, "403"));
    assert(!MatchesMarkerFilter(partial, "dl>=10"));
    assert(MatchesMarkerFilter(untested, "untested"));
    assert(!MatchesMarkerFilter(untested, "tested"));
    assert(!MatchesMarkerFilter(good, "untested"));
    assert(MatchesMarkerFilter(good, "tested ul>=4"));
    assert(MatchesMarkerFilter(partial, "tested"));

    MarkerFilterInput standalonePingOk;
    standalonePingOk.latencyMs = 77;
    assert(MatchesMarkerFilter(standalonePingOk, "pass tested ping<100 ping:pass"));
    assert(!MatchesMarkerFilter(standalonePingOk, "fail untested"));

    MarkerFilterInput standaloneFail;
    standaloneFail.latencyMs = -1;
    assert(MatchesMarkerFilter(standaloneFail, "fail tested ping:fail"));
    assert(!MatchesMarkerFilter(standaloneFail, "pass"));

    // Compliance ordering: full 3/3 precedes partial 1/2 which precedes untested
    assert(CompareCompliance(good.latencyMs, good.dlBps, good.markers,
                             partial.latencyMs, partial.dlBps, partial.markers, false) < 0);
    assert(CompareCompliance(partial.latencyMs, partial.dlBps, partial.markers,
                             untested.latencyMs, untested.dlBps, untested.markers, false) < 0);
    // Reversed sort still keeps unmeasured after measured, while flipping measured scores
    assert(CompareCompliance(good.latencyMs, good.dlBps, good.markers,
                             partial.latencyMs, partial.dlBps, partial.markers, true) > 0);
    assert(CompareCompliance(partial.latencyMs, partial.dlBps, partial.markers,
                             untested.latencyMs, untested.dlBps, untested.markers, true) < 0);

    MarkerFilterInput chainAndService;
    chainAndService.markers = {
        {"chain_ping", "Through reference", true, ""},
        {"service_check", "Service checks", false, "AI Studio HTTP 403"},
    };
    assert(MatchesMarkerFilter(chainAndService, "chain:pass services:fail"));
    assert(!MatchesMarkerFilter(chainAndService, "chain:fail"));


    // Mixed markers + numeric fallbacks + stage-specific untested
    MarkerFilterInput mixed;
    mixed.latencyMs = 74;
    mixed.dlBps = 0;
    mixed.markers = {{"service_check", "Service check", false, "403"}};
    assert(MatchesMarkerFilter(mixed, "ping:pass"));
    assert(!MatchesMarkerFilter(mixed, "ping:fail"));
    assert(MatchesMarkerFilter(mixed, "services:fail"));
    assert(MatchesMarkerFilter(mixed, "dl:untested"));
    assert(MatchesMarkerFilter(mixed, "chain:untested"));
    assert(MatchesMarkerFilter(mixed, "ping:pass services:fail dl:untested"));
    assert(!MatchesMarkerFilter(mixed, "ping:pass dl:pass"));

    std::cout << "MarkerFilterTest passed\n";
    return 0;
}
