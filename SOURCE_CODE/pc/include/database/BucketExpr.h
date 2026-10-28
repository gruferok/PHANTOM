#pragma once

#include <string>

namespace Configs {
    // SQL expression that buckets `bucket_start` (epoch seconds) into
    // local-calendar buckets of `bucketSecs`, for a viewer sitting at
    // `utcOffsetSecs`, and yields the epoch second of the local boundary. Plain
    // std::string on purpose: the stats repos embed it in their queries, and
    // its arithmetic is what BucketExprTest (and the sqlite check under
    // tools/verify) execute directly.
    std::string trafficBucketExpr(long long bucketSecs, long long utcOffsetSecs);
} // namespace Configs
