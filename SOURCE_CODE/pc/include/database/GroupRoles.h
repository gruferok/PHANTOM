#pragma once

#include <QHash>

namespace Configs {
    // What a group is for. Not a property a group carries: a group is the
    // quarantine because another group points its quarantine_group_id at it,
    // and the pool because the settings say so. So a role is resolved from the
    // relationships between groups rather than stored on the row - which also
    // means no migration and no second place for the truth to live.
    enum class GroupRole {
        Ordinary = 0,
        Pool,
        Alive,
        Quarantine,
        Chains,
    };

    struct GroupRelation {
        GroupRole role = GroupRole::Ordinary;
        // The group this one is a satellite of, -1 for Ordinary and Pool.
        int parentID = -1;
    };

    // Role and parent of every group that has one, in a single pass. Groups
    // absent from the result are Ordinary, which value() returns for free.
    //
    // Needed away from the UI because filing a run's results depends on it: a
    // plan run on a satellite must file into its parent's satellites instead of
    // growing satellites of its own.
    [[nodiscard]] QHash<int, GroupRelation> ResolveGroupRelations();

    [[nodiscard]] GroupRelation RelationOf(int groupID);
} // namespace Configs
