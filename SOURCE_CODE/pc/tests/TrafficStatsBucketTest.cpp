// v2: V2-316 — the bucket boundary is a floor, and SQLite's "/" does not floor.
//
// The expression in include/database/BucketExpr.h is the whole rule for how a usage
// row lands on the dashboard's day/hour axis, so it is checked against a real SQLite
// rather than against a re-reading of the string: a test that only asserted the shape
// of the SQL would pass with the old, truncating expression in place. The amalgamation
// is the one already in 3rdparty/SQLiteCpp, so this pins exactly the SQL engine the
// application ships.

#include "include/database/BucketExpr.h"

#include <sqlite3.h>

#include <cstdio>

namespace {
    int failures = 0;
    sqlite3 *db = nullptr;

    // The reference: floor division done in C, which truncates exactly like SQLite,
    // so the correction is written out rather than borrowed from a library.
    long long floorDiv(const long long x, const long long b) {
        long long q = x / b;
        const long long r = x % b;
        if (r != 0 && ((r < 0) != (b < 0))) --q;
        return q;
    }

    long long runExpr(const std::string &expr, const long long bucketStart) {
        const std::string sql = "SELECT " + expr + " FROM (SELECT " +
                                std::to_string(bucketStart) + " AS bucket_start)";
        sqlite3_stmt *stmt = nullptr;
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) {
            std::fprintf(stderr, "prepare failed: %s\n  in: %s\n", sqlite3_errmsg(db), sql.c_str());
            ++failures;
            return 0;
        }
        long long got = 0;
        if (sqlite3_step(stmt) == SQLITE_ROW) got = sqlite3_column_int64(stmt, 0);
        else {
            std::fprintf(stderr, "step failed: %s\n", sqlite3_errmsg(db));
            ++failures;
        }
        sqlite3_finalize(stmt);
        return got;
    }

    void check(const long long bucketSecs, const long long offsetSecs, const long long ts) {
        const auto expr = Configs::BucketExpr(bucketSecs, offsetSecs);
        const long long got = runExpr(expr, ts);
        const long long want = floorDiv(ts + offsetSecs, bucketSecs) * bucketSecs - offsetSecs;
        if (got == want) return;
        std::fprintf(stderr,
                     "bucket=%lld off=%lld ts=%lld: got %lld, want %lld\n  sql: %s\n",
                     bucketSecs, offsetSecs, ts, got, want, expr.c_str());
        ++failures;
    }
}

int main() {
    if (sqlite3_open(":memory:", &db) != SQLITE_OK) {
        std::fprintf(stderr, "cannot open an in-memory database\n");
        return 1;
    }

    // Every combination the dashboard can produce: the two bucket sizes it charts,
    // and offsets from UTC-14 to UTC+14, against timestamps on both sides of 1970.
    const long long buckets[] = {60, 3600, 86400};
    const long long offsets[] = {-50400, -28800, -19800, 0, 19800, 28800, 50400};
    const long long stamps[] = {-1000000, -28801, -28800, -1, 0, 1, 28800, 43200,
                                86399, 86400, 1700000000};

    for (const long long b : buckets)
        for (const long long off : offsets)
            for (const long long ts : stamps) check(b, off, ts);

    // The exact case from the card: a device that has not synced yet (ts 0), viewed
    // from UTC-8. Truncation put it in 28800 — a day that had not begun — and floor
    // puts it in -57600.
    {
        const long long got = runExpr(Configs::BucketExpr(86400, -28800), 0);
        if (got != -57600) {
            std::fprintf(stderr, "the V2-316 case: got %lld, want -57600\n", got);
            ++failures;
        }
    }

    // A bucket start must never land after the row it describes. This is the property
    // the truncating version broke, stated directly, for every offset and stamp.
    for (const long long off : offsets)
        for (const long long ts : stamps) {
            const long long got = runExpr(Configs::BucketExpr(3600, off), ts);
            if (got > ts) {
                std::fprintf(stderr, "bucket start %lld is after the row %lld (off %lld)\n",
                             got, ts, off);
                ++failures;
            }
        }

    // Boundaries must be exactly one bucket apart and aligned to the local grid.
    for (const long long off : offsets) {
        const long long a = runExpr(Configs::BucketExpr(86400, off), 1700000000);
        const long long b = runExpr(Configs::BucketExpr(86400, off), 1700000000 + 86400);
        if (b - a != 86400) {
            std::fprintf(stderr, "consecutive days %lld and %lld are %lld apart\n", a, b, b - a);
            ++failures;
        }
        if ((a + off) % 86400 != 0) {
            std::fprintf(stderr, "boundary %lld is not on the local day grid (off %lld)\n", a, off);
            ++failures;
        }
    }

    sqlite3_close(db);

    if (failures == 0) {
        std::puts("TrafficStatsBucketTest: ok");
        return 0;
    }
    std::fprintf(stderr, "TrafficStatsBucketTest: %d failure(s)\n", failures);
    return 1;
}
