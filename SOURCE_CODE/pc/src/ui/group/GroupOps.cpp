#include "include/ui/group/GroupOps.h"

#include "include/configs/outbounds/autoselector.h"
#include "include/configs/outbounds/chain.h"
#include "include/database/GroupRoles.h"
#include "include/database/GroupsRepo.h"
#include "include/database/PoolSourcesRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/BlacklistRepo.h"
#include "include/database/entities/Group.h"
#include "include/database/entities/Profile.h"
#include "include/global/Configs.hpp"
#include "include/global/Utils.hpp"
#include "include/ui/group/GroupRole.h"

#include <QComboBox>
#include <QDate>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QSet>
#include <QVBoxLayout>

namespace {
    using namespace Configs;

    // Profiles handled per round trip to the database. Sized to keep one chunk's
    // worth of profiles in memory at a time: the pool routinely holds six
    // figures of them, and loading the lot to copy it would be the largest
    // allocation the program ever makes.
    constexpr int kChunk = 2000;

    // Above this, copying or moving takes long enough that starting it by
    // accident from a context menu is worth one question first.
    constexpr int kConfirmAbove = 500;

    QString uniqueGroupName(const QString& base) {
        QSet<QString> taken;
        for (const int groupID : dataManager->groupsRepo->GetAllGroupIds()) {
            if (const auto group = dataManager->groupsRepo->GetGroup(groupID); group != nullptr) {
                taken.insert(group->name);
            }
        }
        const QString first = QObject::tr("%1 (copy)").arg(base);
        if (!taken.contains(first)) return first;
        for (int n = 2;; ++n) {
            const QString candidate = QObject::tr("%1 (copy %2)").arg(base).arg(n);
            if (!taken.contains(candidate)) return candidate;
        }
    }

    QString makeUniqueName(const QString& base) {
        QSet<QString> taken;
        for (const int groupID : dataManager->groupsRepo->GetAllGroupIds()) {
            if (const auto group = dataManager->groupsRepo->GetGroup(groupID); group != nullptr) {
                taken.insert(group->name);
            }
        }
        if (!taken.contains(base)) return base;
        for (int n = 2;; ++n) {
            const QString candidate = QObject::tr("%1 (%2)").arg(base).arg(n);
            if (!taken.contains(candidate)) return candidate;
        }
    }

    QString groupLabel(const std::shared_ptr<Group>& group) {
        const auto role = RelationOf(group->id).role;
        if (role == GroupRole::Ordinary) return group->name;
        return QStringLiteral("%1 — %2").arg(group->name, UI::GroupRoleName(role));
    }

    // Copies everything about a group except its identity and its satellites.
    void copyGroupSettings(const std::shared_ptr<Group>& from, const std::shared_ptr<Group>& to) {
        to->url = from->url;
        to->info = from->info;
        to->archive = from->archive;
        to->skip_auto_update = from->skip_auto_update;
        to->auto_clear_unavailable = from->auto_clear_unavailable;
        to->front_proxy_id = from->front_proxy_id;
        to->landing_proxy_id = from->landing_proxy_id;
        to->identity_id = from->identity_id;
        to->pipeline_plan_id = from->pipeline_plan_id;
        to->recheck_minutes = from->recheck_minutes;
        to->column_width = from->column_width;
        to->test_sort_by = from->test_sort_by;
        to->traffic_sort_by = from->traffic_sort_by;
        to->type_sort_by = from->type_sort_by;
        to->test_items_to_show = from->test_items_to_show;

        // Left alone on purpose:
        //   chain/quarantine/alive ids - the copy makes its own on first use,
        //     rather than filing its rejects into the original's quarantine;
        //   recheck_last - a copy has never been checked, whatever the original
        //     had done, and inheriting the stamp would delay its first run;
        //   reference_profile_id - set by the caller, which knows whether the
        //     reference was itself one of the copied profiles.
    }

    // A standalone copy of one profile. Round-tripping through the outbound's
    // own JSON is what the database already does to store and reload a profile,
    // so a copy made this way is exactly as complete as a restart makes it.
    std::shared_ptr<Profile> cloneProfile(const std::shared_ptr<Profile>& original) {
        if (original == nullptr || original->outbound == nullptr) return nullptr;
        auto clone = ProfilesRepo::NewProfile(original->type);
        if (clone == nullptr || clone->outbound == nullptr) return nullptr;
        clone->outbound->ParseFromJson(original->outbound->ExportToJson());
        clone->name = clone->outbound->name;
        // Test results are deliberately not carried over. They were measured for
        // the original, and the whole point of a duplicate is to measure it
        // separately - starting it with borrowed numbers would defeat that on
        // the first screen the user looks at.
        return clone;
    }

    // Points cloned chains and selectors at the copies rather than at the
    // originals. Without this a duplicated group would look right and quietly
    // keep driving the group it was copied from.
    void remapInternalReferences(const QList<int>& cloneIDs, const QHash<int, int>& old2new, int newGroupID) {
        for (int offset = 0; offset < cloneIDs.size(); offset += kChunk) {
            auto chunk = dataManager->profilesRepo->GetProfileBatch(cloneIDs.mid(offset, kChunk));
            QList<std::shared_ptr<Profile>> touched;
            for (const auto& profile : chunk) {
                if (profile == nullptr || profile->outbound == nullptr) continue;

                if (auto* chainOut = dynamic_cast<chain*>(profile->outbound.get()); chainOut != nullptr) {
                    QList<int> remapped;
                    remapped.reserve(chainOut->list.size());
                    // A hop outside the copied group keeps pointing where it
                    // did: it was never duplicated, so there is no copy to aim
                    // at, and dropping it would silently shorten the chain.
                    for (const int hop : chainOut->list) remapped.append(old2new.value(hop, hop));
                    chainOut->list = remapped;
                    touched.append(profile);
                    continue;
                }

                if (auto* selector = dynamic_cast<autoSelector*>(profile->outbound.get()); selector != nullptr) {
                    selector->gid = newGroupID;
                    touched.append(profile);
                }
            }
            if (!touched.isEmpty()) dataManager->profilesRepo->SaveBatchNow(touched);
        }
    }

    // Asks which group to pour the source into. Returns -1 when cancelled.
    int askTargetGroup(int sourceID, QWidget* parent) {
        QDialog dialog(parent);
        dialog.setWindowTitle(QObject::tr("Merge group"));

        auto* layout = new QVBoxLayout(&dialog);
        auto* prompt = new QLabel(QObject::tr("Move every profile of this group into:"), &dialog);
        prompt->setWordWrap(true);
        layout->addWidget(prompt);

        auto* picker = new QComboBox(&dialog);
        for (const int groupID : dataManager->groupsRepo->GetGroupsTabOrder()) {
            if (groupID == sourceID) continue;
            const auto group = dataManager->groupsRepo->GetGroup(groupID);
            if (group == nullptr) continue;
            picker->addItem(groupLabel(group), groupID);
        }
        if (picker->count() == 0) {
            MessageBoxInfo(QObject::tr("Merge group"), QObject::tr("There is no other group to merge into."));
            return -1;
        }
        layout->addWidget(picker);

        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        layout->addWidget(buttons);

        if (dialog.exec() != QDialog::Accepted) return -1;
        return picker->currentData().toInt();
    }
} // namespace

namespace UI::GroupOps {
    int Duplicate(int groupID, QWidget* parent) {
        auto source = dataManager->groupsRepo->GetGroup(groupID);
        if (source == nullptr) return -1;

        const auto sourceProfiles = source->Profiles();
        if (sourceProfiles.size() > kConfirmAbove &&
            QMessageBox::question(parent, QObject::tr("Duplicate group"),
                                  QObject::tr("Copy \"%1\" and all %2 of its profiles? This writes %2 new "
                                              "profiles and may take a while.")
                                      .arg(source->name)
                                      .arg(sourceProfiles.size())) != QMessageBox::Yes) {
            return -1;
        }

        auto copy = Configs::GroupsRepo::NewGroup();
        copy->name = uniqueGroupName(source->name);
        copyGroupSettings(source, copy);
        if (!dataManager->groupsRepo->AddGroup(copy)) {
            MessageBoxWarning(QObject::tr("Duplicate group"), QObject::tr("The copy could not be created."));
            return -1;
        }

        QHash<int, int> old2new;
        QList<int> cloneIDs;
        old2new.reserve(sourceProfiles.size());
        cloneIDs.reserve(sourceProfiles.size());

        for (int offset = 0; offset < sourceProfiles.size(); offset += kChunk) {
            const auto slice = sourceProfiles.mid(offset, kChunk);
            const auto originals = dataManager->profilesRepo->GetProfileBatch(slice);

            QList<std::shared_ptr<Profile>> clones;
            QList<int> clonedFrom;
            clones.reserve(originals.size());
            clonedFrom.reserve(originals.size());
            for (const auto& original : originals) {
                auto clone = cloneProfile(original);
                if (clone == nullptr) continue;
                clones.append(clone);
                clonedFrom.append(original->id);
            }
            if (clones.isEmpty()) continue;

            // AddProfileBatch assigns ids in the order it was given, to exactly
            // the profiles that arrived unsaved - which is all of them here - so
            // the two lists stay aligned.
            if (!dataManager->profilesRepo->AddProfileBatch(clones, copy->id)) continue;
            for (int i = 0; i < clones.size(); ++i) {
                old2new.insert(clonedFrom[i], clones[i]->id);
                cloneIDs.append(clones[i]->id);
            }
        }

        remapInternalReferences(cloneIDs, old2new, copy->id);

        // Preserve pool source ownership on cloned profiles so the Source column
        // stays populated in duplicated groups as well.
        if (dataManager->poolSourcesRepo != nullptr && !old2new.isEmpty()) {
            const auto owners = dataManager->poolSourcesRepo->Owners();
            QList<QPair<int, int>> clonedOwners;
            clonedOwners.reserve(old2new.size());
            for (auto it = old2new.constBegin(); it != old2new.constEnd(); ++it) {
                const int sourceId = owners.value(it.key(), -1);
                if (sourceId >= 0) clonedOwners.append({it.value(), sourceId});
            }
            if (!clonedOwners.isEmpty()) {
                dataManager->poolSourcesRepo->SetOwnerBatch(clonedOwners);
            }
        }

        // A reference that was one of the copied servers becomes the copy of it;
        // one borrowed from another group (which is how the pool is meant to be
        // set up) still points where it did.
        copy->reference_profile_id =
            old2new.value(source->reference_profile_id, source->reference_profile_id);
        dataManager->groupsRepo->Save(copy);

        MW_show_log(QObject::tr("[groups] Duplicated \"%1\" into \"%2\" with %3 profiles.")
                        .arg(source->name, copy->name)
                        .arg(cloneIDs.size()));
        return copy->id;
    }

    bool Merge(int sourceID, QWidget* parent) {
        auto source = dataManager->groupsRepo->GetGroup(sourceID);
        if (source == nullptr) return false;

        const auto moving = source->Profiles();
        if (moving.isEmpty()) {
            MessageBoxInfo(QObject::tr("Merge group"), QObject::tr("\"%1\" has no profiles to merge.").arg(source->name));
            return false;
        }

        const int targetID = askTargetGroup(sourceID, parent);
        if (targetID < 0) return false;
        auto target = dataManager->groupsRepo->GetGroup(targetID);
        if (target == nullptr) return false;

        if (moving.size() > kConfirmAbove &&
            QMessageBox::question(parent, QObject::tr("Merge group"),
                                  QObject::tr("Move all %1 profiles from \"%2\" into \"%3\"?")
                                      .arg(moving.size())
                                      .arg(source->name, target->name)) != QMessageBox::Yes) {
            return false;
        }

        int moved = 0;
        for (int offset = 0; offset < moving.size(); offset += kChunk) {
            const auto slice = moving.mid(offset, kChunk);
            auto profiles = dataManager->profilesRepo->GetProfileBatch(slice);

            QList<int> movedIDs;
            movedIDs.reserve(profiles.size());
            for (const auto& profile : profiles) {
                if (profile == nullptr) continue;
                profile->gid = targetID;
                // A selector tracks a group by id, and the group it tracked is
                // the one being emptied - and very possibly deleted a moment
                // later by the prompt below. Moved without this it would go on
                // selecting from a group that no longer exists. Chains need no
                // such fixing: a move does not change any profile's id.
                if (profile->outbound != nullptr) {
                    if (auto* selector = dynamic_cast<autoSelector*>(profile->outbound.get());
                        selector != nullptr && selector->gid == sourceID) {
                        selector->gid = targetID;
                    }
                }
                movedIDs.append(profile->id);
            }
            if (movedIDs.isEmpty()) continue;

            source->RemoveProfileBatch(movedIDs);
            target->AddProfileBatch(movedIDs);
            // Written on this thread: the next chunk re-reads the same groups,
            // and a write still in flight would race it.
            dataManager->profilesRepo->SaveBatchNow(profiles);
            moved += movedIDs.size();
        }

        dataManager->groupsRepo->Save(source);
        dataManager->groupsRepo->Save(target);
        MW_show_log(QObject::tr("[groups] Merged %1 profiles from \"%2\" into \"%3\".")
                        .arg(moved)
                        .arg(source->name, target->name));

        // The source is empty now, but deleting it is a separate decision: a
        // subscription group still knows its URL, and removing it means the next
        // update has nowhere to land.
        if (dataManager->groupsRepo->GetAllGroupIds().size() > 1 &&
            QMessageBox::question(parent, QObject::tr("Merge group"),
                                  QObject::tr("\"%1\" is empty now. Delete it?").arg(source->name)) ==
                QMessageBox::Yes) {
            dataManager->groupsRepo->DeleteGroup(sourceID);
        }
        return moved > 0;
    }

    bool ClearBlacklist(int groupID, QWidget* parent) {
        auto group = dataManager->groupsRepo->GetGroup(groupID);
        if (group == nullptr) return false;

        const int count = dataManager->blacklistRepo->Count(groupID);
        if (count == 0) {
            MessageBoxInfo(QObject::tr("Clear blacklist"), QObject::tr("The blacklist is already empty."));
            return false;
        }

        if (QMessageBox::question(parent, QObject::tr("Clear blacklist"),
                                  QObject::tr("Clear the blacklist of \"%1\" (%2 entries)?")
                                      .arg(group->name)
                                      .arg(count)) != QMessageBox::Yes) {
            return false;
        }

        dataManager->blacklistRepo->Clear(groupID);
        MW_show_log(QObject::tr("[groups] Cleared blacklist of \"%1\" (%2 entries).").arg(group->name).arg(count));
        return true;
    }

    int CreateFromBlacklist(int groupID, QWidget* parent) {
        auto source = dataManager->groupsRepo->GetGroup(groupID);
        if (source == nullptr) return -1;

        const auto entries = dataManager->blacklistRepo->List(groupID);
        if (entries.isEmpty()) {
            MessageBoxInfo(QObject::tr("Create group from blacklist"),
                           QObject::tr("The blacklist of \"%1\" is empty.").arg(source->name));
            return -1;
        }

        if (QMessageBox::question(parent, QObject::tr("Create group from blacklist"),
                                  QObject::tr("Rebuild %1 profiles from the blacklist of \"%2\" and put them "
                                              "into a new group?")
                                      .arg(entries.size())
                                      .arg(source->name)) != QMessageBox::Yes) {
            return -1;
        }

        auto target = Configs::GroupsRepo::NewGroup();
        target->name = makeUniqueName(QObject::tr("Retest: %1 %2")
                                          .arg(source->name)
                                          .arg(QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"))));
        if (!dataManager->groupsRepo->AddGroup(target)) {
            MessageBoxWarning(QObject::tr("Create group from blacklist"),
                              QObject::tr("The new group could not be created."));
            return -1;
        }

        int created = 0;
        int skipped = 0;
        for (int offset = 0; offset < entries.size(); offset += kChunk) {
            const int end = std::min<int>(offset + kChunk, static_cast<int>(entries.size()));
            QList<std::shared_ptr<Profile>> profiles;
            profiles.reserve(end - offset);

            for (int i = offset; i < end; ++i) {
                const auto& entry = entries[i];
                std::shared_ptr<Profile> profile;

                if (!entry.outbound_json.isEmpty()) {
                    profile = ProfilesRepo::NewProfile(entry.type);
                    if (profile && profile->outbound) {
                        const auto doc = QJsonDocument::fromJson(entry.outbound_json.toUtf8());
                        if (!doc.isNull() && doc.isObject()) {
                            profile->outbound->ParseFromJson(doc.object());
                            profile->name = profile->outbound->name;
                        } else {
                            profile = nullptr;
                        }
                    }
                }

                // Fallback for legacy rows that have no JSON but might be parsable from identity
                if (profile == nullptr) {
                    profile = ProfilesRepo::NewProfile(entry.type);
                    if (profile && profile->outbound) {
                        // The identity key starts with type|, followed by compact JSON
                        const int pipe = entry.identity_key.indexOf('|');
                        if (pipe > 0) {
                            const auto json = entry.identity_key.mid(pipe + 1).toUtf8();
                            const auto doc = QJsonDocument::fromJson(json);
                            if (!doc.isNull() && doc.isObject()) {
                                profile->outbound->ParseFromJson(doc.object());
                                profile->name = profile->outbound->name;
                            } else {
                                profile = nullptr;
                            }
                        } else {
                            profile = nullptr;
                        }
                    }
                }

                if (profile != nullptr) {
                    profiles.append(profile);
                } else {
                    skipped++;
                }
            }

            if (!profiles.isEmpty()) {
                if (dataManager->profilesRepo->AddProfileBatch(profiles, target->id)) {
                    created += profiles.size();
                } else {
                    skipped += profiles.size();
                }
            }
        }

        MessageBoxInfo(QObject::tr("Create group from blacklist"),
                       QObject::tr("Created group \"%1\" with %2 profiles (%3 skipped).")
                           .arg(target->name)
                           .arg(created)
                           .arg(skipped));

        MW_show_log(QObject::tr("[groups] Created retest group \"%1\" from \"%2\" blacklist (%3 profiles).")
                        .arg(target->name, source->name)
                        .arg(created));

        return target->id;
    }
} // namespace UI::GroupOps
