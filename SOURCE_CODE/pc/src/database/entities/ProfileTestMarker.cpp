#include "include/database/entities/ProfileTestMarker.h"

#include <QObject>

namespace Configs {
    QString ProfileTestMarkerDisplayName(const QString& stageID) {
        if (stageID == QLatin1String(TestMarkerIDs::DirectPing)) return QObject::tr("Direct ping");
        if (stageID == QLatin1String(TestMarkerIDs::ChainPing)) return QObject::tr("Through reference");
        if (stageID == QLatin1String(TestMarkerIDs::MaxLatency)) return QObject::tr("Latency ceiling");
        if (stageID == QLatin1String(TestMarkerIDs::MinSpeed)) return QObject::tr("Speed floor");
        if (stageID == QLatin1String(TestMarkerIDs::ServiceCheck)) return QObject::tr("Service checks");
        if (stageID == QLatin1String(TestMarkerIDs::ReferenceSpeed)) return QObject::tr("Reference speed");
        if (stageID == QLatin1String(TestMarkerIDs::ReferencePreflight)) return QObject::tr("Reference preflight");
        if (stageID == QLatin1String(TestMarkerIDs::ServiceWatchdog)) return QObject::tr("Service watchdog");
        if (stageID == QLatin1String(TestMarkerIDs::Compliance)) return QObject::tr("Overall compliance");
        return stageID;
    }

    namespace {
        qint64 markerSpeed(const ProfileTestMarker& marker) {
            return marker.dl_bps > 0 ? marker.dl_bps : marker.ul_bps;
        }

        int compareQInt64(const qint64 a, const qint64 b, const bool descending) {
            if (a == b) return 0;
            if (descending) return a < b ? -1 : 1;
            return a > b ? -1 : 1;
        }
    } // namespace

    int CompareProfileTestMarkers(const ProfileTestMarker* a, const ProfileTestMarker* b,
                                  const QString& stageID, const bool descending) {
        if ((a == nullptr) != (b == nullptr)) return a != nullptr ? -1 : 1;
        if (a == nullptr) return 0;

        if (stageID == QLatin1String(TestMarkerIDs::ReferenceSpeed)) {
            // This criterion is explicitly a speed sort, not another pass/fail
            // grouping. A measured below-floor rate still has a useful value.
            const auto speedA = markerSpeed(*a);
            const auto speedB = markerSpeed(*b);
            // A failed/preflight marker without a throughput value must not win
            // just because the user reversed the direction.
            if ((speedA > 0) != (speedB > 0)) return speedA > 0 ? -1 : 1;
            return compareQInt64(speedA, speedB, descending);
        }

        if (a->passed != b->passed) {
            const bool aFirst = descending ? !a->passed : a->passed;
            return aFirst ? -1 : 1;
        }
        if ((a->latency_ms >= 0) != (b->latency_ms >= 0)) return a->latency_ms >= 0 ? -1 : 1;
        if (a->latency_ms >= 0 && a->latency_ms != b->latency_ms) {
            // Latency is the one metric whose ordinary direction is ascending.
            if (descending) return a->latency_ms > b->latency_ms ? -1 : 1;
            return a->latency_ms < b->latency_ms ? -1 : 1;
        }
        const auto speedA = markerSpeed(*a);
        const auto speedB = markerSpeed(*b);
        if ((speedA > 0) != (speedB > 0)) return speedA > 0 ? -1 : 1;
        return compareQInt64(speedA, speedB, descending);
    }
}
