#include "include/database/entities/Group.h"

#include <QSet>
#include <QtTest>

#include <atomic>
#include <thread>
#include <vector>

class GroupTest : public QObject {
    Q_OBJECT

private slots:
    void batchDeduplicatesExistingAndRepeatedIds() {
        Configs::Group group;
        QVERIFY(group.AddProfile(1));

        group.AddProfileBatch({1, 2, 2, 3, 2, 3, 4});

        QCOMPARE(group.Profiles(), QList<int>({1, 2, 3, 4}));
        // These calls used to recurse into HasProfile() while already holding the non-recursive
        // mutex once HasProfile itself was made thread-safe.
        QVERIFY(group.HasProfile(2));
        QVERIFY(group.RemoveProfile(2));
        QVERIFY(!group.HasProfile(2));
    }

    void replacementIsOrderedAndDeduplicated() {
        Configs::Group group;
        group.AddProfileBatch({9, 8});

        group.ReplaceProfiles({3, 2, 3, 1, 2});

        QCOMPARE(group.Profiles(), QList<int>({3, 2, 1}));
    }

    void negativeIndicesAreRejected() {
        Configs::Group group;
        group.AddProfileBatch({1, 2, 3});

        QVERIFY(!group.SwapProfiles(-1, 1));
        QVERIFY(!group.SwapProfiles(1, -1));
        QVERIFY(!group.EmplaceProfile(-1, 1));
        QVERIFY(!group.EmplaceProfile(1, -1));
        QCOMPARE(group.Profiles(), QList<int>({1, 2, 3}));
    }

    void concurrentBatchesAndSnapshotsStayConsistent() {
        Configs::Group group;
        constexpr int writerCount = 4;
        constexpr int idsPerWriter = 250;
        std::atomic<bool> start{false};
        std::atomic<bool> done{false};
        std::atomic<bool> snapshotHadDuplicate{false};
        std::vector<std::thread> threads;

        for (int writer = 0; writer < writerCount; ++writer) {
            threads.emplace_back([&, writer] {
                while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
                QList<int> ids;
                for (int i = 0; i < idsPerWriter; ++i) {
                    const int id = writer * idsPerWriter + i;
                    ids << id << id; // every input row is deliberately duplicated
                }
                group.AddProfileBatch(ids);
            });
        }
        std::thread reader([&] {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            while (!done.load(std::memory_order_acquire)) {
                QSet<int> seen;
                const auto snapshot = group.Profiles();
                for (const int id : snapshot) {
                    if (seen.contains(id)) snapshotHadDuplicate = true;
                    seen.insert(id);
                }
            }
        });

        start.store(true, std::memory_order_release);
        for (auto& thread : threads) thread.join();
        done.store(true, std::memory_order_release);
        reader.join();

        QVERIFY(!snapshotHadDuplicate.load());
        const auto result = group.Profiles();
        QCOMPARE(result.size(), writerCount * idsPerWriter);
        QCOMPARE(QSet<int>(result.begin(), result.end()).size(), result.size());
    }
};

QTEST_GUILESS_MAIN(GroupTest)
#include "GroupTest.moc"
