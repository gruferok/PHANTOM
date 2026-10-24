#include "include/database/entities/Group.h"

#include <QSet>

namespace Configs
{
    QList<int> Group::Profiles() const {
        QMutexLocker locker(&mutex);
        return profiles;
    }

    void Group::ReplaceProfiles(const QList<int>& IDs) {
        QSet<int> unique;
        QList<int> replacement;
        replacement.reserve(IDs.size());
        for (const int id : IDs) {
            if (unique.contains(id)) continue;
            unique.insert(id);
            replacement.append(id);
        }
        QMutexLocker locker(&mutex);
        profiles = replacement;
    }

    bool Group::AddProfile(int ID)
    {
        QMutexLocker locker(&mutex);
        if (profiles.contains(ID)) return false;
        profiles.append(ID);
        return true;
    }

    bool Group::AddProfileBatch(const QList<int>& IDs) {
        QMutexLocker locker(&mutex);
        QSet<int> currentProfiles;
        for (const auto& profileID : profiles) currentProfiles.insert(profileID);
        for (auto profileID : IDs) {
            // Add accepted ids to the set too: contains() alone rejected existing members but
            // accepted a duplicate that appeared earlier in this same batch repeatedly.
            if (currentProfiles.contains(profileID)) continue;
            currentProfiles.insert(profileID);
            profiles.append(profileID);
        }
        return true;
    }

    bool Group::RemoveProfile(int ID)
    {
        QMutexLocker locker(&mutex);
        if (!profiles.contains(ID)) return false;
        profiles.removeAll(ID);
        return true;
    }

    bool Group::RemoveProfileBatch(const QList<int>& IDs) {
        QSet<int> toDel;
        for (auto ID : IDs) toDel.insert(ID);

        QList<int> newIDs;
        QMutexLocker locker(&mutex);
        for (auto inID : profiles) {
            if (!toDel.contains(inID)) newIDs.append(inID);
        }
        profiles = newIDs;
        return true;
    }

    bool Group::SwapProfiles(int idx1, int idx2)
    {
        QMutexLocker locker(&mutex);
        if (idx1 < 0 || idx2 < 0 || profiles.size() <= idx1 || profiles.size() <= idx2) return false;
        profiles.swapItemsAt(idx1, idx2);
        return true;
    }

    bool Group::EmplaceProfile(int idx, int newIdx)
    {
        QMutexLocker locker(&mutex);
        if (idx < 0 || newIdx < 0 || profiles.size() <= idx || profiles.size() <= newIdx) return false;
        profiles.insert(newIdx + 1, profiles[idx]);
        if (idx < newIdx) profiles.remove(idx);
        else profiles.remove(idx + 1);
        return true;
    }

    bool Group::HasProfile(int ID) const
    {
        QMutexLocker locker(&mutex);
        return profiles.contains(ID);
    }
}
