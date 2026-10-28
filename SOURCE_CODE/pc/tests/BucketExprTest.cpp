// A3-02 (rev/3.md): local-calendar bucket arithmetic must floor, not truncate.
//
// The bug this covers: the bucket expression used SQLite integer division,
// which truncates toward zero. For a viewer west of UTC the shifted epoch
// (bucket_start + offset) can be negative, and there `x / b * b` rounds up, so
// rows landed one bucket too late - a UTC-5 viewer's epoch-0 row reported a
// daily bucket of 18000 instead of -68400. The expression now subtracts the
// positive modulo instead of dividing, which floors for either sign and is
// identical to the old form wherever x is non-negative (no stored data moves).
//
// The exact-string checks below pin the SQL; the same expression is executed
// against a real SQLite (with negative epochs and both-sign offsets) by
// tools/verify's bucket-expr check, which compiles this module.

#include "include/database/BucketExpr.h"

#include <cstdio>
#include <string>

namespace {
    int failures = 0;

    void check(const bool condition, const char *expression, const int line) {
        if (condition) return;
        std::fprintf(stderr, "BucketExprTest.cpp:%d: %s\n", line, expression);
        ++failures;
    }

    void checkExpr(const long long bucket, const long long offset, const std::string& expected) {
        const std::string actual = Configs::trafficBucketExpr(bucket, offset);
        check(actual == expected, "expression shape", __LINE__);
        if (actual != expected) {
            std::fprintf(stderr, "  bucket=%lld offset=%lld\n  expected: %s\n  actual:   %s\n",
                         bucket, offset, expected.c_str(), actual.c_str());
        }
    }

    void offsetIsParenthesised() {
        // A negative offset must survive as "+ (-18000)" / "- (-18000)": a bare
        // minus would flip the arithmetic.
        checkExpr(3600, -18000,
                  "((bucket_start + (-18000)) - (((bucket_start + (-18000)) % 3600) + 3600) % 3600) - (-18000)");
        checkExpr(60, 0,
                  "((bucket_start + (0)) - (((bucket_start + (0)) % 60) + 60) % 60) - (0)");
        checkExpr(86400, 12600,
                  "((bucket_start + (12600)) - (((bucket_start + (12600)) % 86400) + 86400) % 86400) - (12600)");
    }

    void noPlainIntegerDivisionRemains() {
        // The truncating form is what the bug was; the expression must not
        // contain a bare `/ b` anywhere.
        for (const auto& [bucket, offset] : {std::pair{60, 0}, {3600, -18000}, {86400, 54000}}) {
            const std::string expr = Configs::trafficBucketExpr(bucket, offset);
            check(expr.find("/") == std::string::npos, "no integer division in the expression", __LINE__);
        }
    }
} // namespace

int main() {
    offsetIsParenthesised();
    noPlainIntegerDivisionRemains();
    if (failures == 0) {
        std::printf("BucketExprTest: all checks passed\n");
        return 0;
    }
    std::printf("BucketExprTest: %d check(s) failed\n", failures);
    return 1;
}
