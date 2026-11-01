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
    // Floor, not truncation. SQLite's `/` truncates toward zero and `%` keeps the
    // sign of the dividend, and the two only agree for a non-negative numerator.
    // They disagree exactly where it matters least and hurts most: `bucket_start`
    // comes from the device clock, and a machine that has not synced yet writes
    // buckets near epoch 0, where `bucket_start + off` is negative for every
    // viewer west of UTC. Truncating there returns a bucket start *after* the row
    // (V2-316): ts=0, off=-28800 gave 28800 instead of -57600, so the row was
    // counted on a day that had not started yet.
    //
    // Normalising the remainder into [0, b) is what turns the division into a
    // floor. `inline` keeps this out of the linker's way in the unity build.
    inline std::string BucketExpr(long long bucketSecs, long long utcOffsetSecs) {
        const std::string b = std::to_string(bucketSecs);
        const std::string off = std::to_string(utcOffsetSecs);
        // Parenthesised so a negative (west-of-UTC) offset stays valid: "+ (-28800)".
        const std::string x = "bucket_start + (" + off + ")";
        const std::string rem = "(((" + x + ") % " + b + ") + " + b + ") % " + b;
        return "(((" + x + ") - (" + rem + ")) / " + b + ") * " + b + " - (" + off + ")";
    }

} // namespace Configs
