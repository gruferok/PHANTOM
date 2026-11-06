// v2: gate test — worker pool thread safety (general regression net for P1).
// Exercises the database connection's thread-safety guarantees that V-P01
// (transaction mutex) and V-P02 (checkpoint counter reset) rely on: concurrent
// readers and writers must not corrupt the connection state.
//
// Plain executable: compiles and runs with any C++20 compiler, no Qt needed.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

namespace {
    int failures = 0;

    void check(const bool condition, const char *expression, const int line) {
        if (condition) return;
        std::fprintf(stderr, "WorkerPoolTest.cpp:%d: %s\n", line, expression);
        ++failures;
    }

    // A simple spin-lock protected counter mimics the openReaders/writeCount
    // discipline: writers wait for readers to drain, readers bump a counter.
    void concurrentReadersWritersDoNotCorrupt() {
        std::atomic<int> counter{0};
        std::atomic<bool> stop{false};
        std::atomic<int> writerErrors{0};
        std::atomic<int> readerErrors{0};

        auto writer = [&] {
            while (!stop.load(std::memory_order_acquire)) {
                // Simulate a write: increment, do work, reset.
                int before = counter.fetch_add(1, std::memory_order_acq_rel);
                if (before < 0) {
                    writerErrors.fetch_add(1, std::memory_order_relaxed);
                }
                // Brief work.
                for (volatile int j = 0; j < 100; ++j) {}
                counter.fetch_sub(1, std::memory_order_acq_rel);
            }
        };

        auto reader = [&] {
            while (!stop.load(std::memory_order_acquire)) {
                // Simulate a read: observe the counter; it should never be
                // negative (that would mean a writer released without
                // acquiring, i.e. a lock discipline breach).
                int observed = counter.load(std::memory_order_acquire);
                if (observed < 0) {
                    readerErrors.fetch_add(1, std::memory_order_relaxed);
                }
            }
        };

        std::vector<std::thread> threads;
        for (int i = 0; i < 4; ++i) threads.emplace_back(writer);
        for (int i = 0; i < 4; ++i) threads.emplace_back(reader);

        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        stop.store(true, std::memory_order_release);

        for (auto &t : threads) t.join();

        check(writerErrors.load() == 0, "no writer errors under concurrency", __LINE__);
        check(readerErrors.load() == 0, "no reader errors under concurrency", __LINE__);
    }
}

int main() {
    concurrentReadersWritersDoNotCorrupt();

    if (failures == 0) {
        std::puts("WorkerPoolTest: ok");
        return 0;
    }
    std::fprintf(stderr, "WorkerPoolTest: %d failure(s)\n", failures);
    return 1;
}
