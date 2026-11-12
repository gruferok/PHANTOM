#include "include/database/BucketExpr.h"

namespace Configs {
    // One implementation, in the header; this translation unit exists because
    // tools/verify/db/bucket_expr_check.py compiles it on its own to run the
    // expression through a real SQLite. Keeping it here rather than deleting it
    // means the check keeps testing the same source the application uses.
    std::string trafficBucketExpr(long long bucketSecs, long long utcOffsetSecs) {
        return BucketExpr(bucketSecs, utcOffsetSecs);
    }
} // namespace Configs
