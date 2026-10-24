#include "include/testing/ServiceWatchdog.h"

#include "include/database/GroupRoles.h"
#include "include/database/GroupsRepo.h"
#include "include/database/PoolSourcesRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/ServiceChecksRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/entities/Group.h"
#include "include/database/entities/Profile.h"
#include "include/database/entities/ServiceCheck.h"
#include "include/global/Configs.hpp"
#include "include/stats/autoselector/AutoSelectorMonitor.hpp"
#include "include/testing/BrowserSession.h"
#include "include/testing/ServiceTestDriver.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QMutex>
#include <QSet>

#include <atomic>

namespace Configs {
    namespace {
        QMutex stateMutex;
        // Members this build has caught being refused. Held by tag, which is
        // only meaningful inside one built config - hence the group tag beside
        // it, so a rebuild starts the judgement over.
        QSet<QString> blockedTags;
        QString watchedGroupTag;

        // Hands the group to the best member that has not been caught. An empty
        // tag releases the pin, which is what the core wants when there is
        // nothing left to prefer.
        // `blocked` is passed in rather than read from the shared set: one
        // caller already holds the lock, and QMutex does not nest.
        void steerAway(const Stats::AutoSelectorView& view, const QSet<QString>& blocked,
                       const std::function<void(const QString&)>& log) {
            const Stats::AutoSelectorMemberView* best = nullptr;
            for (const auto& member : view.members) {
                if (!member.isUsable()) continue;
                if (blocked.contains(member.tag)) continue;
                if (best == nullptr || member.rank < best->rank) best = &member;
            }

            if (best == nullptr) {
                // Everything built has been refused. Releasing the pin is the
                // honest move: the core's own ranking is no worse than ours at
                // this point, and holding a preference for a server we have
                // condemned would only stop it failing over.
                if (log) {
                    log(QObject::tr("every member of the running group was refused by the check; "
                                    "handing selection back to the core"));
                }
                (void) Stats::autoSelectorMonitor->RequestSelect({});
                return;
            }

            const QString error = Stats::autoSelectorMonitor->RequestSelect(best->tag);
            if (!error.isEmpty()) {
                if (log) log(QObject::tr("could not switch to \"%1\": %2").arg(best->name, error));
                return;
            }
            if (log) log(QObject::tr("switched to \"%1\".").arg(best->name));
        }

        // Files the refused server out of the group of servers that passed the
        // plan, so the next config built does not offer it again.
        //
        // Only ever from a group that holds survivors. A server sitting in an
        // ordinary subscription is one the user put there, and moving it out
        // from under them because one service said no is not this function's
        // decision to make.
        void demote(const int profileID, const std::function<void(const QString&)>& log) {
            const auto profile = dataManager->profilesRepo->GetProfile(profileID);
            if (profile == nullptr) return;

            const auto relation = RelationOf(profile->gid);
            if (relation.role != GroupRole::Alive || relation.parentID < 0) return;

            auto from = dataManager->groupsRepo->GetGroup(profile->gid);
            auto parent = dataManager->groupsRepo->GetGroup(relation.parentID);
            if (from == nullptr || parent == nullptr) return;
            const int quarantineID = parent->quarantine_group_id;
            if (quarantineID < 0) return;
            auto quarantine = dataManager->groupsRepo->GetGroup(quarantineID);
            if (quarantine == nullptr) return;

            from->RemoveProfile(profileID);
            quarantine->AddProfile(profileID);
            profile->gid = quarantineID;
            dataManager->profilesRepo->Save(profile);
            dataManager->groupsRepo->Save(from);
            dataManager->groupsRepo->Save(quarantine);
            dataManager->poolSourcesRepo->MarkQuarantined(profileID, QDateTime::currentSecsSinceEpoch());

            if (log) log(QObject::tr("moved it to \"%1\".").arg(quarantine->name));
        }
    } // namespace

    void ServiceWatchdog::Reset() {
        QMutexLocker lock(&stateMutex);
        blockedTags.clear();
        watchedGroupTag.clear();
    }

    void ServiceWatchdog::Tick(const std::function<void(const QString&)>& log) {
        const int checkID = dataManager->settingsRepo->watchdog_check_id;
        if (checkID < 0) return;
        const auto check = dataManager->serviceChecksRepo->GetCheck(checkID);
        if (check == nullptr) return;
        if (Stats::autoSelectorMonitor == nullptr || !Stats::autoSelectorMonitor->Active()) return;

        // Live cookies from PHANTOM's browser for a check that wants them - before
        // the snapshot below, so the snapshot describes the moment of the probe.
        // Fail-fast: the watchdog never opens the login window and never waits
        // for one (the pipeline and the dialog own that). A dead session is said
        // once, not every tick, and the tick is skipped.
        const auto resolved =
            BrowserSession::Resolve(*check, [] { return QCoreApplication::closingDown(); }, true);
        {
            static std::atomic<bool> sessionBroken{false};
            if (resolved.cancelled) return;
            if (!resolved.error.isEmpty()) {
                if (!sessionBroken.exchange(true) && log) {
                    log(QObject::tr("\"%1\" cannot run: %2").arg(check->name, resolved.error));
                }
                return;
            }
            if (sessionBroken.exchange(false) && log) {
                log(QObject::tr("\"%1\" has a Google session again.").arg(check->name));
            }
        }

        const auto view = Stats::autoSelectorMonitor->Snapshot();
        if (!view.valid) return;
        // The core has decided the local link is down and frozen its ranking.
        // Nothing may be judged while that is true: every server on earth looks
        // refused from a machine with no working connection, and condemning them
        // all is exactly the damage this is supposed to prevent.
        if (view.suspended) return;
        if (view.selectedProfileID < 0 || view.selectedTag.isEmpty()) return;

        {
            QMutexLocker lock(&stateMutex);
            if (view.groupTag != watchedGroupTag) {
                blockedTags.clear();
                watchedGroupTag = view.groupTag;
            }
            // Already caught, and the core has handed it back to us anyway.
            // Steering again costs nothing; spending a request to re-learn what
            // we know does.
            if (blockedTags.contains(view.selectedTag)) {
                const QSet<QString> blocked = blockedTags;
                lock.unlock();
                steerAway(view, blocked, log);
                return;
            }
        }

        const auto outcomes = ServiceTestDriver::Run({view.selectedProfileID}, *resolved.check, 1);
        const auto outcome = outcomes.value(view.selectedProfileID);

        // A check whose session or key has expired answers "no verdict" on
        // every tick, and the watchdog would sit there blind without a word.
        // Said once when it happens and once when it clears, not per tick.
        {
            static std::atomic<bool> blind{false};
            const bool undecided = outcome.verdict == QLatin1String(Verdict::Unknown) && outcome.error.isEmpty();
            if (undecided && !blind.exchange(true) && log) {
                log(QObject::tr("\"%1\" decided nothing (HTTP %2) - its session or key has probably "
                                "expired, so the watchdog cannot see region blocks until it is refreshed.")
                        .arg(check->name)
                        .arg(outcome.status));
            } else if (!undecided && outcome.error.isEmpty() && blind.exchange(false) && log) {
                log(QObject::tr("\"%1\" is deciding again.").arg(check->name));
            }
        }

        // Only a refusal counts. "Unreachable" is the selector's own business -
        // it probes far more often than this does and will have moved already -
        // and treating silence as a refusal here would quarantine a server for a
        // request that happened to time out.
        if (outcome.verdict != QLatin1String(Verdict::RegionBlocked)) return;

        if (log) {
            log(QObject::tr("\"%1\" is up but \"%2\" refuses it.").arg(view.selectedName, check->name));
        }

        QSet<QString> blocked;
        {
            QMutexLocker lock(&stateMutex);
            blockedTags.insert(view.selectedTag);
            blocked = blockedTags;
        }
        demote(view.selectedProfileID, log);
        steerAway(view, blocked, log);
    }
} // namespace Configs
