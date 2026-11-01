#pragma once

#include <string>

namespace Configs {

    // SQL fragment computing a row's local-aligned bucket start:
    //
    //     floor((bucket_start + off) / b) * b - off
    //
    // Shifting by the viewer's UTC offset before dividing snaps each bucket to the
    // local calendar boundary; subtracting it back makes the result the epoch of
    // that boundary.
    //
    // Floor, not truncation (V2-316). SQLite's integer `/` truncates toward zero,
    // and `buckets_start + off` is negative for every viewer west of UTC once the
    // epoch is small — which is where an unsynced device's clock sits. Truncating
    // there returned a bucket start *after* the row: ts=0, off=-28800 gave 28800
    // instead of -57600, so the row was counted on a day that had not begun.
    //
    // The form below subtracts the positive modulo instead of dividing at all:
    // `x - ((x % b) + b) % b` is the floor multiple of b for either sign of x, and
    // is bit-for-bit the old `x / b * b` wherever x is non-negative, so no stored
    // row moves. Written twice by two people the same day (agent-3's A3-02 and my
    // V2-316) with the same arithmetic; this is the version without a division.
    inline std::string BucketExpr(long long bucketSecs, long long utcOffsetSecs) {
        const std::string b = std::to_string(bucketSecs);
        const std::string off = std::to_string(utcOffsetSecs);
        // Parenthesised so a negative (west-of-UTC) offset stays valid: "+ (-28800)".
        const std::string x = "bucket_start + (" + off + ")";
        return "((" + x + ") - (((" + x + ") % " + b + ") + " + b + ") % " + b + ") - (" + off + ")";
    }

    // The same function under the name it was written with in parallel (A3-02).
    // One implementation, two names, on purpose: both test suites pin this rule —
    // tests/BucketExprTest.cpp checks the exact SQL text, tests/TrafficStatsBucketTest.cpp
    // runs it against the vendored SQLite — and neither should have to be re-derived
    // to satisfy the other's spelling. Declared rather than inlined only because
    // tools/verify compiles src/database/BucketExpr.cpp as its own translation unit.
    std::string trafficBucketExpr(long long bucketSecs, long long utcOffsetSecs);

} // namespace Configs
