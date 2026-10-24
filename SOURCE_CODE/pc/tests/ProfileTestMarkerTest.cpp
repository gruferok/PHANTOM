#include "include/database/entities/ProfileTestMarker.h"

#include <QtTest>

using Configs::CompareProfileTestMarkers;
using Configs::ProfileTestMarker;
using Configs::TestMarkerIDs::DirectPing;
using Configs::TestMarkerIDs::ReferenceSpeed;

class ProfileTestMarkerTest : public QObject {
    Q_OBJECT

    static ProfileTestMarker marker(const bool passed, const qint64 latency = -1, const qint64 speed = -1) {
        ProfileTestMarker result;
        result.stage_id = QLatin1String(DirectPing);
        result.passed = passed;
        result.latency_ms = latency;
        result.dl_bps = speed;
        return result;
    }

private slots:
    void passFailAndUnknownOrdering() {
        const auto passed = marker(true);
        const auto failed = marker(false);
        const auto stage = QString::fromLatin1(DirectPing);

        QVERIFY(CompareProfileTestMarkers(&passed, &failed, stage, false) < 0);
        QVERIFY(CompareProfileTestMarkers(&failed, &passed, stage, false) > 0);
        QVERIFY(CompareProfileTestMarkers(&failed, nullptr, stage, false) < 0);
        QVERIFY(CompareProfileTestMarkers(nullptr, &passed, stage, false) > 0);
        QCOMPARE(CompareProfileTestMarkers(nullptr, nullptr, stage, false), 0);

        // Reversing swaps pass/fail, but never promotes an unmeasured row.
        QVERIFY(CompareProfileTestMarkers(&failed, &passed, stage, true) < 0);
        QVERIFY(CompareProfileTestMarkers(&failed, nullptr, stage, true) < 0);
        QVERIFY(CompareProfileTestMarkers(nullptr, &failed, stage, true) > 0);
    }

    void latencyUsesItsOwnDirection() {
        const auto fast = marker(true, 40);
        const auto slow = marker(true, 200);
        const auto stage = QString::fromLatin1(DirectPing);

        QVERIFY(CompareProfileTestMarkers(&fast, &slow, stage, false) < 0);
        QVERIFY(CompareProfileTestMarkers(&slow, &fast, stage, true) < 0);
        QCOMPARE(CompareProfileTestMarkers(&fast, &fast, stage, false), 0);
    }

    void referenceSpeedIsPrimaryAndKeepsBelowFloorValues() {
        auto belowFloorButFaster = marker(false, -1, 500000);
        auto passedButSlower = marker(true, -1, 100000);
        belowFloorButFaster.stage_id = QLatin1String(ReferenceSpeed);
        passedButSlower.stage_id = QLatin1String(ReferenceSpeed);
        const auto stage = QString::fromLatin1(ReferenceSpeed);

        // Unlike an ordinary marker sort, ReferenceSpeed compares throughput
        // before the stage's pass/fail flag.
        QVERIFY(CompareProfileTestMarkers(&belowFloorButFaster, &passedButSlower, stage, false) < 0);
        QVERIFY(CompareProfileTestMarkers(&passedButSlower, &belowFloorButFaster, stage, true) < 0);
        QVERIFY(CompareProfileTestMarkers(&belowFloorButFaster, nullptr, stage, true) < 0);
    }

    void missingMetricsStayLastInBothDirections() {
        const auto measuredLatency = marker(true, 50);
        const auto noLatency = marker(true);
        const auto pingStage = QString::fromLatin1(DirectPing);
        for (const bool descending : {false, true}) {
            QVERIFY(CompareProfileTestMarkers(&measuredLatency, &noLatency, pingStage, descending) < 0);
            QVERIFY(CompareProfileTestMarkers(&noLatency, &measuredLatency, pingStage, descending) > 0);
        }

        auto measuredSpeed = marker(false, -1, 1000);
        auto noSpeed = marker(false);
        measuredSpeed.stage_id = QLatin1String(ReferenceSpeed);
        noSpeed.stage_id = QLatin1String(ReferenceSpeed);
        const auto speedStage = QString::fromLatin1(ReferenceSpeed);
        for (const bool descending : {false, true}) {
            QVERIFY(CompareProfileTestMarkers(&measuredSpeed, &noSpeed, speedStage, descending) < 0);
            QVERIFY(CompareProfileTestMarkers(&noSpeed, &measuredSpeed, speedStage, descending) > 0);
        }
    }

    void comparatorHasStrictWeakOrdering() {
        const auto a = marker(true, 20, 1000);
        const auto b = marker(true, 20, 1000);
        const auto c = marker(false, 10, 5000);
        const auto stage = QString::fromLatin1(DirectPing);

        QCOMPARE(CompareProfileTestMarkers(&a, &b, stage, false), 0);
        QCOMPARE(CompareProfileTestMarkers(&b, &a, stage, false), 0);
        QCOMPARE(CompareProfileTestMarkers(&a, &a, stage, false), 0);
        const int ab = CompareProfileTestMarkers(&a, &b, stage, false);
        const int bc = CompareProfileTestMarkers(&b, &c, stage, false);
        const int ac = CompareProfileTestMarkers(&a, &c, stage, false);
        QVERIFY(ab == 0 || (ab < 0) == (ac < 0));
        QVERIFY(bc == 0 || (bc < 0) == (ac < 0));
    }
};

QTEST_GUILESS_MAIN(ProfileTestMarkerTest)
#include "ProfileTestMarkerTest.moc"
