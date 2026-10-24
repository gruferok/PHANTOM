#pragma once
#include <QList>
#include <QMutex>
#include <QString>

#include "include/ui/group/GroupSort.hpp"

namespace Configs
{
    enum class testBy : int {
        latency = 0,
        dlSpeed,
        ulSpeed,
        ipOut
    };

    enum class testShowItems : int {
        all = 0,
        none,
        ipOnly,
        speedOnly
    };

    enum class trafficBy : int {
        total = 0,
        dl,
        ul
    };

    enum class typeBy : int {
        byType = 0,
        bySecurity
    };

    class Group {
    public:
        mutable QMutex mutex;
        int id = -1;
        bool archive = false;
        bool skip_auto_update = false;
        bool auto_clear_unavailable = false;
        QString name = "";
        QString url = "";
        QString info = "";
        qint64 sub_last_update = 0;
        int front_proxy_id = -1;
        int landing_proxy_id = -1;

        // PHANTOM: per-subscription testing and fetch behaviour. Every one of
        // these is -1 by default, meaning "fall back to the global setting" or
        // "create the target group on first use" - an untouched subscription
        // behaves exactly as it did upstream.
        int reference_profile_id = -1; // the server trusted to be reachable
        int identity_id = -1;          // client persona used when fetching
        int pipeline_plan_id = -1;     // which test pipeline to run
        int chain_group_id = -1;       // where chained survivors are filed
        int quarantine_group_id = -1;  // where rejected profiles are filed
        int alive_group_id = -1;       // where profiles that passed the whole plan are filed

        // How often the plan is re-run on this group unprompted, in minutes;
        // 0 is off, which is where every group starts. A run moves profiles
        // between groups, so nothing may start doing that on a timer until the
        // user asks for it. The last run is stamped so that closing the program
        // past the interval triggers a run on the next launch instead of
        // restarting the clock.
        int recheck_minutes = 0;
        qint64 recheck_last = 0;

        // v2: per-subscription auto-update schedule.
        //
        // Two modes, decided by which field is set rather than by a third enum
        // column: a non-empty `auto_update_at` ("HH:MM", local time) means
        // "daily at", otherwise a positive `auto_update_minutes` means "every N
        // minutes", and with neither the group follows the global
        // `sub_auto_update`. `auto_update_last` is stamped before each scheduled
        // run, so a window missed while the program was closed is caught up on
        // the next tick instead of restarting the clock - and a run that fails
        // is not retried every minute.
        int auto_update_minutes = 0;
        QString auto_update_at = "";
        qint64 auto_update_last = 0;

        // True when this subscription updates on a schedule of its own, and is
        // therefore left out of the global sweep. Deliberately independent of
        // `skip_auto_update`, which only ever meant "leave me out of the global
        // sweep": an explicit schedule is an explicit instruction.
        [[nodiscard]] bool HasOwnUpdateSchedule() const {
            return !auto_update_at.isEmpty() || auto_update_minutes > 0;
        }

        // list ui
        QList<int> column_width;
        QList<int> calculated_column_width; // memory only, no need to save to db
        QList<int> profiles;
        int scroll_last_profile = -1;
        testBy test_sort_by = testBy::latency;
        trafficBy traffic_sort_by = trafficBy::total;
        typeBy type_sort_by = typeBy::byType;
        testShowItems test_items_to_show = testShowItems::all;
        // Selected dynamic marker sort. Runtime UI state; markers themselves are
        // persisted by ProfilesRepo. Empty means ordinary manual sorting.
        QString marker_sort_by;
        // Memory only, not persisted. Pairs of (profileID, row as displayed).
        QList<std::pair<int, int>> selectedProfilesIdIdxPairs;

        Group() = default;

        void clearCalculatedColumnWidth();

        [[nodiscard]] QList<int> Profiles() const;

        // Atomically replace membership order (subscription refresh/deserialize).
        // Duplicate ids are collapsed at their first position.
        void ReplaceProfiles(const QList<int>& IDs);

        bool SortProfiles(GroupSortAction method);

        bool RemoveProfile(int ID);

        bool RemoveProfileBatch(const QList<int>& IDs);

        bool AddProfile(int ID);

        bool AddProfileBatch(const QList<int>& IDs);

        bool SwapProfiles(int idx1, int idx2);

        bool EmplaceProfile(int idx, int newIdx);

        [[nodiscard]] bool HasProfile(int ID) const;
    };
}// namespace Configs
