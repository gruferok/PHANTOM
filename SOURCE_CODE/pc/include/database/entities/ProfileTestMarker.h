#pragma once

#include <QString>

namespace Configs {
    // Persistent outcome of one pipeline stage for one profile. A missing marker
    // means "not measured"; it is deliberately different from a failed marker.
    // Metric fields use -1 for "not applicable" and otherwise retain the value
    // measured by this particular stage, so marker sorting never has to consult a
    // later, unrelated test result.
    struct ProfileTestMarker {
        QString stage_id;
        bool passed = false;
        qint64 measured_at = 0;
        QString reason;
        qint64 latency_ms = -1;
        qint64 dl_bps = -1;
        qint64 ul_bps = -1;
    };

    // Stable IDs are stored in the database; translated names are UI only.
    namespace TestMarkerIDs {
        constexpr const char* DirectPing = "direct_ping";
        constexpr const char* ChainPing = "chain_ping";
        constexpr const char* MaxLatency = "max_latency";
        constexpr const char* MinSpeed = "min_speed";
        constexpr const char* ServiceCheck = "service_check";
        // Throughput of the candidate reached through the group's reference.
        // Kept separate from min_speed: one is a routed measurement, the other
        // may be a direct measurement with a plan-specific acceptance floor.
        constexpr const char* ReferenceSpeed = "reference_speed";
        constexpr const char* ReferencePreflight = "reference_preflight";
        constexpr const char* ServiceWatchdog = "service_watchdog";
        // Pseudo-marker ID for overall compliance ranking across all recorded
        // stage markers, latency, and throughput.
        constexpr const char* Compliance = "__compliance__";
    }

    QString ProfileTestMarkerDisplayName(const QString& stageID);

    // Three-way comparison used by Group::SortProfiles. nullptr means that the
    // profile has no marker for this stage. Negative = a sorts before b, zero =
    // equivalent. Unmarked profiles are last in both directions.
    int CompareProfileTestMarkers(const ProfileTestMarker* a, const ProfileTestMarker* b,
                                  const QString& stageID, bool descending);
}
