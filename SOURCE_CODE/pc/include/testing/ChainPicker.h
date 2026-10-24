#pragma once

// v2: chain editor — which hop the auto-pick tries next, and in what order.
//
// The dialog gathers what the rows already know (test markers, latency, the
// server identity) and this decides the rest. Kept out of the widget for the
// usual reason: the rules are the part that can be wrong, and they can be
// reasoned about — and tested — without a database, a core, or a click.
//
// Deliberately plain C++ and not Qt types: the rules are pure, and a test for
// them then needs nothing but a compiler.

#include <string>
#include <vector>

namespace ChainPicker {
    // What the auto-pick needs to know about one profile of the chosen group.
    struct Candidate {
        int profileID = -1;
        // ProfileFilter::IdentityKey. The same server listed twice (two
        // subscriptions, two names) is still one server, and one chain may not
        // visit it twice.
        std::string identity;
        // False for a kind that can never be a hop: a chain (nesting is refused by
        // the editor) or an auto selector (it moves to another member on its own).
        bool usable = true;
        // Some hop already in the chain being assembled is this same server.
        bool alreadyInChain = false;

        // What earlier tests left on the row. The whole point of the auto-pick is
        // to use these instead of measuring the group again, so they are what
        // decides the order.
        bool chainMarkerPassed = false;   // chain_ping passed: this server already carried a chain
        bool directMarkerPassed = false;  // direct_ping passed: it answers on its own
        int latencyMs = 0;                // 0 = never measured
        long long dlBps = 0;              // 0 = never measured
    };

    // Where a candidate sits in the order. Named rather than numbered so the
    // dialog can say why a hop was tried first.
    enum class Tier {
        ProvenInChain,   // chain_ping passed
        AnswersDirectly, // direct_ping passed
        Measured,        // a latency or a rate was measured, no marker either way
        Untried,         // nothing known; tried last, and only within the attempt limit
    };

    Tier tierOf(const Candidate &candidate);

    // The order to try candidates in, best first, at most `limit` of them.
    //
    // A known good chain comes first because it is the likeliest to work now, then
    // whatever answered a direct ping, then anything carrying a measurement, then
    // the never-measured. Within a tier: faster first, then more download, then by
    // id so two runs over the same group answer in the same order.
    //
    // Candidates that can never be a hop (see Candidate::usable, ::alreadyInChain)
    // are dropped, and repeats of one server are collapsed to the best-ranked of
    // them. A `limit` of zero or less means "no cap".
    std::vector<int> orderCandidates(const std::vector<Candidate> &candidates, int limit = 8);
} // namespace ChainPicker
