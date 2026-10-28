#include "include/database/BucketExpr.h"

namespace Configs {
    std::string trafficBucketExpr(long long bucketSecs, long long utcOffsetSecs) {
        const std::string b = std::to_string(bucketSecs);
        const std::string off = std::to_string(utcOffsetSecs);
        // floor((bucket_start + off) / b) * b - off, written without a division.
        // SQLite's integer `/` truncates toward zero, not toward negative
        // infinity, so where `bucket_start + off` is negative (a west-of-UTC
        // offset at a small epoch) `x / b * b` rounded the wrong way and landed
        // such rows one bucket too late - a UTC-5 viewer's epoch-0 row started
        // at 18000 instead of -68400. `x - ((x % b) + b) % b` is the floor
        // multiple of b for either sign of x, and bit-for-bit identical to
        // `x / b * b` wherever x is non-negative, so no stored data moves.
        // Wrapping off in parens keeps a negative (west-of-UTC) offset valid:
        // "+ (-28800)" / "- (-28800)".
        return "((bucket_start + (" + off + ")) - (((bucket_start + (" + off + ")) % " + b + ") + " + b +
               ") % " + b + ") - (" + off + ")";
    }
} // namespace Configs
