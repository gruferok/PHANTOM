// v2: chain editor — candidate ordering for the auto-pick.

#include "include/testing/ChainPicker.h"

#include <algorithm>
#include <limits>
#include <set>

namespace ChainPicker {
    namespace {
        int tierIndex(const Tier tier) {
            switch (tier) {
                case Tier::ProvenInChain: return 0;
                case Tier::AnswersDirectly: return 1;
                case Tier::Measured: return 2;
                case Tier::Untried: break;
            }
            return 3;
        }

        // A never-measured latency sorts after every measured one. It is the
        // largest int rather than a special case in the comparison, so the
        // comparator below stays one expression.
        int latencyKey(const int latencyMs) {
            return latencyMs > 0 ? latencyMs : std::numeric_limits<int>::max();
        }
    } // namespace

    Tier tierOf(const Candidate &candidate) {
        if (candidate.chainMarkerPassed) return Tier::ProvenInChain;
        if (candidate.directMarkerPassed) return Tier::AnswersDirectly;
        if (candidate.latencyMs > 0 || candidate.dlBps > 0) return Tier::Measured;
        return Tier::Untried;
    }

    std::vector<int> orderCandidates(const std::vector<Candidate> &candidates, const int limit) {
        std::vector<Candidate> usable;
        usable.reserve(candidates.size());
        for (const auto &candidate : candidates) {
            if (!candidate.usable) continue;
            // A hop that is already present must never be added twice: one server
            // twice in a chain is a hop that carries nothing.
            if (candidate.alreadyInChain) continue;
            usable.push_back(candidate);
        }

        std::stable_sort(usable.begin(), usable.end(), [](const Candidate &a, const Candidate &b) {
            const int tierA = tierIndex(tierOf(a));
            const int tierB = tierIndex(tierOf(b));
            if (tierA != tierB) return tierA < tierB;
            if (latencyKey(a.latencyMs) != latencyKey(b.latencyMs))
                return latencyKey(a.latencyMs) < latencyKey(b.latencyMs);
            if (a.dlBps != b.dlBps) return a.dlBps > b.dlBps;
            return a.profileID < b.profileID;
        });

        std::vector<int> ordered;
        std::set<std::string> seenIdentities;
        std::set<int> seenIDs;
        for (const auto &candidate : usable) {
            if (limit > 0 && static_cast<int>(ordered.size()) >= limit) break;
            if (candidate.profileID >= 0 && !seenIDs.insert(candidate.profileID).second) continue;
            // Only a real identity collapses rows: an empty one (a failed export)
            // is not evidence that two servers are the same.
            if (!candidate.identity.empty() && !seenIdentities.insert(candidate.identity).second)
                continue;
            ordered.push_back(candidate.profileID);
        }
        return ordered;
    }
} // namespace ChainPicker
