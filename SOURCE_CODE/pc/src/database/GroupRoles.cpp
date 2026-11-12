#include "include/database/GroupRoles.h"

#include "include/database/GroupsRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/entities/Group.h"
#include "include/global/Configs.hpp"

namespace Configs {
    QHash<int, GroupRelation> ResolveGroupRelations() {
        QHash<int, GroupRelation> relations;

        const int poolID = dataManager->settingsRepo->pool_group_id;
        if (poolID >= 0) relations.insert(poolID, {GroupRole::Pool, -1});

        for (const int gid : dataManager->groupsRepo->GetAllGroupIds()) {
            const auto group = dataManager->groupsRepo->GetGroup(gid);
            if (group == nullptr) continue;

            // The pool is never anyone's satellite. Guarding the case costs one
            // comparison and stops a stray id in some group's alive_group_id
            // from turning the pool itself into a satellite, which would send
            // its rejects somewhere unexpected.
            const auto claim = [&](const int satelliteID, const GroupRole role) {
                if (satelliteID < 0 || satelliteID == poolID || satelliteID == gid) return;
                relations.insert(satelliteID, {role, gid});
            };
            claim(group->alive_group_id, GroupRole::Alive);
            claim(group->quarantine_group_id, GroupRole::Quarantine);
            claim(group->chain_group_id, GroupRole::Chains);
        }

        return relations;
    }

    GroupRelation RelationOf(const int groupID) {
        return ResolveGroupRelations().value(groupID, {});
    }
} // namespace Configs
