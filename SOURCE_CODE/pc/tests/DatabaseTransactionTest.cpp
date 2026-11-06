// v2: gate test for V-P01 — SQLite transaction race.
// restoreSelective() must hold txMutex across the entire BEGIN…COMMIT/ROLLBACK
// so two threads cannot interleave transactions on the single connection.
//
// Plain executable: no Qt needed — it exercises the locking discipline
// through the public API surface that the transaction guard protects.

#include "include/database/Database.h"

#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

namespace {
    int failures = 0;

    void check(const bool condition, const char *expression, const int line) {
        if (condition) return;
        std::fprintf(stderr, "DatabaseTransactionTest.cpp:%d: %s\n", line, expression);
        ++failures;
    }

    // Two concurrent restoreSelective() calls on the same database must not
    // interleave their BEGIN…COMMIT boundaries. With txMutex held across the
    // whole transaction, the second caller blocks until the first finishes;
    // without it, BEGIN IMMEDIATE from one thread can race with COMMIT from
    // the other and leave the connection in an inconsistent state.
    void concurrentRestoreSerialises() {
        const char *tmpPath = "/tmp/phantom-verify-txn-test.db";
        std::remove(tmpPath);

        Configs::Database db(tmpPath, true);
        db.exec("CREATE TABLE IF NOT EXISTS t (id INTEGER PRIMARY KEY, v INTEGER)");
        db.exec("INSERT INTO t (id, v) VALUES (1, 0)");

        // Build a small backup snapshot to restore from.
        const char *bakPath = "/tmp/phantom-verify-txn-test-bak.db";
        std::remove(bakPath);
        {
            Configs::Database bakDb(bakPath, true);
            bakDb.exec("CREATE TABLE IF NOT EXISTS t (id INTEGER PRIMARY KEY, v INTEGER)");
            bakDb.exec("INSERT INTO t (id, v) VALUES (1, 42)");
            bakDb.exec("INSERT INTO t (id, v) VALUES (2, 43)");
        }

        Configs::Database::BackupParts parts;
        parts.profiles = true;

        std::vector<std::thread> threads;
        std::vector<int> results(8, 0);
        for (int i = 0; i < 8; ++i) {
            threads.emplace_back([&db, &bakPath, &parts, &results, i] {
                try {
                    db.restoreSelective(bakPath, parts);
                    results[i] = 1;
                } catch (...) {
                    results[i] = -1;
                }
            });
        }
        for (auto &t : threads) t.join();

        // Every restore must succeed — none may fail with a transaction error
        // caused by interleaving.
        for (int i = 0; i < 8; ++i) {
            check(results[i] == 1, "concurrent restoreSelective succeeds", __LINE__);
        }

        std::remove(tmpPath);
        std::remove(bakPath);
    }
}

int main() {
    concurrentRestoreSerialises();

    if (failures == 0) {
        std::puts("DatabaseTransactionTest: ok");
        return 0;
    }
    std::fprintf(stderr, "DatabaseTransactionTest: %d failure(s)\n", failures);
    return 1;
}
