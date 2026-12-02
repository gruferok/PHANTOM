#include "include/testing/MarkerFilter.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace Configs {
namespace {

std::string toLower(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::string trim(const std::string& s) {
    std::size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    std::size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

bool containsCI(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return true;
    return toLower(haystack).find(toLower(needle)) != std::string::npos;
}

std::vector<std::string> splitTokens(const std::string& raw) {
    std::vector<std::string> tokens;
    std::string cur;
    for (char ch : raw) {
        if (std::isspace(static_cast<unsigned char>(ch)) || ch == ',' || ch == ';') {
            if (!cur.empty()) {
                tokens.push_back(cur);
                cur.clear();
            }
        } else {
            cur.push_back(ch);
        }
    }
    if (!cur.empty()) tokens.push_back(cur);
    return tokens;
}

bool parseDoubleStrict(const std::string& s, double& out) {
    if (s.empty()) return false;
    char* endPtr = nullptr;
    const double v = std::strtod(s.c_str(), &endPtr);
    if (endPtr == s.c_str() || *endPtr != '\0') return false;
    out = v;
    return true;
}

enum class CmpOp { Lt, Le, Gt, Ge, Eq };

bool parseComparison(const std::string& token, const std::vector<std::string>& prefixes, CmpOp& op, double& rhs) {
    const std::string lower = toLower(token);
    for (const auto& prefix : prefixes) {
        if (lower.rfind(prefix, 0) != 0) continue;
        std::string rest = lower.substr(prefix.size());
        if (rest.rfind("<=", 0) == 0) { op = CmpOp::Le; rest = rest.substr(2); }
        else if (rest.rfind(">=", 0) == 0) { op = CmpOp::Ge; rest = rest.substr(2); }
        else if (rest.rfind('<', 0) == 0) { op = CmpOp::Lt; rest = rest.substr(1); }
        else if (rest.rfind('>', 0) == 0) { op = CmpOp::Gt; rest = rest.substr(1); }
        else if (rest.rfind('=', 0) == 0) { op = CmpOp::Eq; rest = rest.substr(1); }
        else continue;
        return parseDoubleStrict(rest, rhs);
    }
    return false;
}

bool compareNumeric(double lhs, CmpOp op, double rhs) {
    switch (op) {
        case CmpOp::Lt: return lhs < rhs;
        case CmpOp::Le: return lhs <= rhs;
        case CmpOp::Gt: return lhs > rhs;
        case CmpOp::Ge: return lhs >= rhs;
        case CmpOp::Eq: return lhs == rhs;
    }
    return false;
}

int passedCount(const std::vector<MarkerSnapshot>& markers) {
    int count = 0;
    for (const auto& m : markers) {
        if (m.passed) ++count;
    }
    return count;
}

int failedCount(const std::vector<MarkerSnapshot>& markers) {
    int count = 0;
    for (const auto& m : markers) {
        if (!m.passed) ++count;
    }
    return count;
}

bool matchesSingleToken(const MarkerFilterInput& input, const std::string& token) {
    const std::string lower = toLower(token);
    if (lower.empty()) return true;

    const int passed = passedCount(input.markers);
    const int failed = failedCount(input.markers);

    const bool isUntested =
        input.latencyMs == 0 && input.dlBps <= 0 && input.ulBps <= 0 && input.markers.empty();
    if (lower == "pass" || lower == "ok" || lower == "alive") {
        if (!input.markers.empty()) return passed > 0 && failed == 0;
        return input.latencyMs > 0 || input.dlBps > 0 || input.ulBps > 0;
    }
    if (lower == "fail" || lower == "dead") {
        if (!input.markers.empty()) return failed > 0;
        return input.latencyMs < 0 || input.dlBps < 0 || input.ulBps < 0;
    }
    if (lower == "untested") {
        return isUntested;
    }
    if (lower == "tested") {
        return !isUntested;
    }
    if (lower == "allpass" || lower == "compliant") {
        return !input.markers.empty() && failed == 0 && passed == static_cast<int>(input.markers.size());
    }

    CmpOp op = CmpOp::Eq;
    double rhs = 0.0;
    if (parseComparison(lower, {"latency", "ping"}, op, rhs)) {
        if (input.latencyMs <= 0) return false;
        return compareNumeric(static_cast<double>(input.latencyMs), op, rhs);
    }
    if (parseComparison(lower, {"dl", "speed"}, op, rhs)) {
        if (input.dlBps <= 0) return false;
        const double dlMbps = static_cast<double>(input.dlBps) * 8.0 / 1'000'000.0;
        return compareNumeric(dlMbps, op, rhs);
    }
    if (parseComparison(lower, {"ul"}, op, rhs)) {
        if (input.ulBps <= 0) return false;
        const double ulMbps = static_cast<double>(input.ulBps) * 8.0 / 1'000'000.0;
        return compareNumeric(ulMbps, op, rhs);
    }
    if (parseComparison(lower, {"markers", "passed"}, op, rhs)) {
        return compareNumeric(static_cast<double>(passed), op, rhs);
    }

    const std::size_t colon = lower.find(':');
    if (colon != std::string::npos && colon > 0 && colon + 1 < lower.size()) {
        const std::string key = lower.substr(0, colon);
        const std::string val = lower.substr(colon + 1);
        if (key == "country") {
            return containsCI(input.country, val);
        }
        const std::string resolvedKey =
            (key == "chain") ? "chain_ping" :
            (key == "services" || key == "service") ? "service_check" :
            (key == "dl" || key == "speed") ? "min_speed" :
            (key == "ping") ? "direct_ping" :
            key;
        auto stageMatches = [&](const MarkerSnapshot& m) -> bool {
            if (containsCI(m.stageId, resolvedKey) || containsCI(m.displayName, resolvedKey)) {
                return true;
            }
            if ((key == "services" || key == "service") && containsCI(m.stageId, "service_watchdog")) {
                return true;
            }
            if ((key == "dl" || key == "ul" || key == "speed" || key == "min_speed") &&
                (containsCI(m.stageId, "min_speed") || containsCI(m.stageId, "reference_speed"))) {
                return true;
            }
            return false;
        };
        if (val == "untested" || val == "none") {
            bool hasMarker = false;
            for (const auto& m : input.markers) {
                if (stageMatches(m)) {
                    hasMarker = true;
                    break;
                }
            }
            if (hasMarker) return false;
            if (key == "ping" || key == "direct_ping") return input.latencyMs == 0;
            if (key == "dl" || key == "speed" || key == "min_speed") return input.dlBps <= 0;
            if (key == "ul") return input.ulBps <= 0;
            return true;
        }
        if (val == "pass" || val == "ok" || val == "fail") {
            const bool wantPass = (val == "pass" || val == "ok");
            bool foundMarker = false;
            for (const auto& m : input.markers) {
                if (!stageMatches(m)) continue;
                foundMarker = true;
                if (m.passed == wantPass) return true;
            }
            if (foundMarker) return false;
            if (key == "ping" || key == "direct_ping") {
                return wantPass ? (input.latencyMs > 0) : (input.latencyMs < 0);
            }
            if (key == "dl" || key == "speed" || key == "min_speed") {
                return wantPass ? (input.dlBps > 0) : (input.dlBps < 0);
            }
            if (key == "ul") {
                return wantPass ? (input.ulBps > 0) : (input.ulBps < 0);
            }
            return false;
        }
    }

    if (containsCI(input.country, token) || containsCI(input.displayTestResult, token)) {
        return true;
    }
    for (const auto& m : input.markers) {
        const std::string glyph = m.passed ? "✓" : "✗";
        if (containsCI(m.stageId, token) || containsCI(m.displayName, token) ||
            containsCI(m.reason, token) || token == glyph) {
            return true;
        }
    }
    return false;
}

} // namespace

bool MatchesMarkerFilter(const MarkerFilterInput& input, const std::string& rawQuery) {
    const std::string trimmed = trim(rawQuery);
    if (trimmed.empty()) return true;
    const auto tokens = splitTokens(trimmed);
    for (const auto& tok : tokens) {
        if (!matchesSingleToken(input, tok)) return false;
    }
    return true;
}

int CompareCompliance(
    const int aLatencyMs, const std::int64_t aDlBps, const std::vector<MarkerSnapshot>& aMarkers,
    const int bLatencyMs, const std::int64_t bDlBps, const std::vector<MarkerSnapshot>& bMarkers,
    const bool descending) {
    const int aTotal = static_cast<int>(aMarkers.size());
    const int bTotal = static_cast<int>(bMarkers.size());
    const bool aMeasured = aTotal > 0 || aLatencyMs != 0 || aDlBps > 0;
    const bool bMeasured = bTotal > 0 || bLatencyMs != 0 || bDlBps > 0;
    if (aMeasured != bMeasured) return aMeasured ? -1 : 1;

    const auto orient = [descending](const int cmpBestFirst) -> int {
        if (cmpBestFirst == 0) return 0;
        return descending ? -cmpBestFirst : cmpBestFirst;
    };

    const int aHasMarkers = aTotal > 0 ? 1 : 0;
    const int bHasMarkers = bTotal > 0 ? 1 : 0;
    if (aHasMarkers != bHasMarkers) return orient(aHasMarkers > bHasMarkers ? -1 : 1);

    if (aTotal > 0 && bTotal > 0) {
        const std::int64_t aPassed = passedCount(aMarkers);
        const std::int64_t bPassed = passedCount(bMarkers);
        const std::int64_t lhs = aPassed * bTotal;
        const std::int64_t rhs = bPassed * aTotal;
        if (lhs != rhs) return orient(lhs > rhs ? -1 : 1);
        if (aPassed != bPassed) return orient(aPassed > bPassed ? -1 : 1);
    }

    const bool aLatOk = aLatencyMs > 0;
    const bool bLatOk = bLatencyMs > 0;
    if (aLatOk != bLatOk) return orient(aLatOk ? -1 : 1);
    if (aLatOk && aLatencyMs != bLatencyMs) {
        return orient(aLatencyMs < bLatencyMs ? -1 : 1);
    }

    const std::int64_t aSpeed = aDlBps > 0 ? aDlBps : 0;
    const std::int64_t bSpeed = bDlBps > 0 ? bDlBps : 0;
    if (aSpeed != bSpeed) return orient(aSpeed > bSpeed ? -1 : 1);
    return 0;
}

} // namespace Configs
