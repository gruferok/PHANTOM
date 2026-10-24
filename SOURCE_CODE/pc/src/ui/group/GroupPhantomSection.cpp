#include "include/ui/group/GroupPhantomSection.h"

#include "include/database/GroupsRepo.h"
#include "include/database/PipelinePlansRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SubIdentitiesRepo.h"
#include "include/database/entities/Group.h"
#include "include/global/Configs.hpp"

#include "include/database/BlacklistRepo.h"
#include "include/ui/phantom/DialogGroupBlacklist.h"

#include <QBoxLayout>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTimeEdit>

namespace {
    // Sentinel for "no choice made". -1 already means that everywhere in the
    // data, so the combo uses the same value rather than inventing another.
    constexpr int kNone = -1;

    void selectByData(QComboBox* combo, int value) {
        const int index = combo->findData(value);
        combo->setCurrentIndex(index >= 0 ? index : 0);
    }

    int currentData(const QComboBox* combo) {
        return combo->currentData().isValid() ? combo->currentData().toInt() : kNone;
    }
} // namespace

GroupPhantomSection::GroupPhantomSection(QWidget* parent, QBoxLayout* layout, QWidget* beforeWidget,
                                         const std::shared_ptr<Configs::Group>& group) {
    auto* box = new QGroupBox(QObject::tr("PHANTOM"), parent);
    auto* form = new QFormLayout(box);

    reference_ = new QComboBox(box);
    reference_->setToolTip(QObject::tr(
        "A server trusted to be reachable. Servers that answer nothing directly are retried through "
        "it, and a run is cancelled outright if it stops answering - which usually means the local "
        "connection is down, not that every server died at once."));
    form->addRow(QObject::tr("Reference server"), reference_);

    identity_ = new QComboBox(box);
    identity_->setToolTip(QObject::tr(
        "Which client this subscription is fetched as: User-Agent, HWID and device headers."));
    form->addRow(QObject::tr("Client identity"), identity_);

    // Worth saying out loud in the dialog: this surprises people who assume the
    // persona only affects whether the panel answers.
    auto* note = new QLabel(QObject::tr(
        "Panels often pick the subscription format from the client identity, so changing it can "
        "change which servers arrive."), box);
    note->setWordWrap(true);
    note->setEnabled(false);
    form->addRow(QString(), note);

    plan_ = new QComboBox(box);
    plan_->setToolTip(QObject::tr("Which sequence of tests the pipeline runs against this subscription."));
    form->addRow(QObject::tr("Test plan"), plan_);

    recheck_ = new QSpinBox(box);
    recheck_->setRange(0, 7 * 24 * 60);
    recheck_->setSpecialValueText(QObject::tr("off"));
    recheck_->setSuffix(QObject::tr(" min"));
    recheck_->setToolTip(QObject::tr(
        "Re-run the plan on this group on its own, this many minutes apart. The clock is kept "
        "across restarts, so a window missed while the program was closed is caught up on the next "
        "launch. Servers that stop working are moved to quarantine; nothing starts on a timer until "
        "a number is set here."));
    form->addRow(QObject::tr("Re-check every"), recheck_);
    if (group != nullptr) recheck_->setValue(group->recheck_minutes);

    // v2: only a subscription has a remote to fetch on a schedule, or a list of
    // servers to refuse from it.
    if (group != nullptr && !group->url.isEmpty()) {
        buildSchedule(box, form, group);

        blacklist_ = new QPushButton(box);
        blacklist_->setToolTip(QObject::tr(
            "Servers banned for this subscription. They are struck out of every update instead of "
            "coming back, and the window is also where a ban is lifted."));
        const auto refreshLabel = [button = blacklist_, group] {
            button->setText(QObject::tr("Blacklist… (%1)")
                                .arg(Configs::dataManager->blacklistRepo->Count(group->id)));
        };
        refreshLabel();
        QObject::connect(blacklist_, &QPushButton::clicked, blacklist_, [button = blacklist_, group, refreshLabel] {
            DialogGroupBlacklist dialog(group, button->window());
            dialog.exec();
            // The dialog can empty the list, and a button still claiming eleven
            // entries would be the only thing on screen saying so.
            refreshLabel();
        });
        form->addRow(QString(), blacklist_);
    }

    fillReference(group);
    fillIdentities(group);
    fillPlans(group);

    const int index = layout->indexOf(beforeWidget);
    layout->insertWidget(index < 0 ? layout->count() : index, box);
}

// v2: per-subscription auto-update schedule
void GroupPhantomSection::buildSchedule(QWidget* box, QFormLayout* form,
                                        const std::shared_ptr<Configs::Group>& group) {
    autoUpdateMode_ = new QComboBox(box);
    autoUpdateMode_->addItem(QObject::tr("as everyone else"), 0);
    autoUpdateMode_->addItem(QObject::tr("every N min"), 1);
    autoUpdateMode_->addItem(QObject::tr("daily at"), 2);
    autoUpdateMode_->setToolTip(QObject::tr(
        "A schedule of its own replaces the global one for this subscription; \"Skip auto update\" "
        "does not affect it. A missed time is caught up on the next launch."));

    autoUpdateMinutes_ = new QSpinBox(box);
    // The same floor as the global setting: anything shorter is a subscription
    // fetched more often than a provider will thank anyone for.
    autoUpdateMinutes_->setRange(30, 7 * 24 * 60);
    autoUpdateMinutes_->setSuffix(QObject::tr(" min"));
    autoUpdateMinutes_->setValue(group->auto_update_minutes >= 30 ? group->auto_update_minutes : 60);

    autoUpdateAt_ = new QTimeEdit(box);
    autoUpdateAt_->setDisplayFormat(QStringLiteral("HH:mm"));
    if (const auto at = QTime::fromString(group->auto_update_at, QStringLiteral("HH:mm")); at.isValid()) {
        autoUpdateAt_->setTime(at);
    } else {
        autoUpdateAt_->setTime(QTime(4, 0));
    }

    auto* row = new QHBoxLayout();
    row->addWidget(autoUpdateMode_);
    row->addWidget(autoUpdateMinutes_);
    row->addWidget(autoUpdateAt_);
    row->addStretch();
    form->addRow(QObject::tr("Auto update"), row);

    if (!group->auto_update_at.isEmpty()) autoUpdateMode_->setCurrentIndex(2);
    else if (group->auto_update_minutes > 0) autoUpdateMode_->setCurrentIndex(1);
    else autoUpdateMode_->setCurrentIndex(0);

    // The widgets rather than `this`: this object is a plain member of the dialog
    // and is destroyed before the dialog's children are, so a callback holding it
    // would be the one thing here that could outlive what it points at. The
    // context object is the combo itself, so the connection dies with it.
    QObject::connect(autoUpdateMode_, &QComboBox::currentIndexChanged, autoUpdateMode_,
                     [minutes = autoUpdateMinutes_, at = autoUpdateAt_](const int index) {
                         minutes->setVisible(index == 1);
                         at->setVisible(index == 2);
                     });
    syncScheduleWidgets();
}

void GroupPhantomSection::syncScheduleWidgets() const {
    if (autoUpdateMode_ == nullptr) return;
    const int mode = autoUpdateMode_->currentIndex();
    autoUpdateMinutes_->setVisible(mode == 1);
    autoUpdateAt_->setVisible(mode == 2);
}

void GroupPhantomSection::fillReference(const std::shared_ptr<Configs::Group>& group) const {
    reference_->addItem(QObject::tr("None"), kNone);
    if (group == nullptr) return;

    // A chain or an auto selector is not a fixed server: the first has hops of
    // its own and the second moves, so neither can be the yardstick.
    const auto offer = [this](int profileID, const QString& prefix) {
        const auto profile = Configs::dataManager->profilesRepo->GetProfile(profileID);
        if (profile == nullptr || profile->outbound == nullptr) return;
        if (profile->type == "chain" || profile->type == "autoselector") return;
        const auto label = profile->outbound->DisplayTypeAndName();
        reference_->addItem(prefix.isEmpty() ? label : prefix + " · " + label, profileID);
    };

    const int poolID = Configs::dataManager->settingsRepo->pool_group_id;
    if (group->id != poolID) {
        // A subscription's reference must be one of its own servers: borrowing
        // one from another group would silently tie the two together.
        for (const int profileID : group->Profiles()) offer(profileID, {});
    } else {
        // The pool is the deliberate exception, and the reason the setting
        // exists. Its own servers are untrusted keys being sifted, so measuring
        // them against one of themselves proves nothing; the yardstick is meant
        // to come from a subscription you actually pay for. The pool and the
        // groups it fills are therefore the only ones left out.
        for (const int groupID : Configs::dataManager->groupsRepo->GetAllGroupIds()) {
            if (groupID == poolID || groupID == group->chain_group_id ||
                groupID == group->quarantine_group_id || groupID == group->alive_group_id) {
                continue;
            }
            const auto candidate = Configs::dataManager->groupsRepo->GetGroup(groupID);
            if (candidate == nullptr) continue;
            for (const int profileID : candidate->Profiles()) offer(profileID, candidate->name);
        }
    }
    selectByData(reference_, group->reference_profile_id);
}

void GroupPhantomSection::fillIdentities(const std::shared_ptr<Configs::Group>& group) const {
    identity_->addItem(QObject::tr("Inherit global settings"), kNone);
    for (const int identityID : Configs::dataManager->subIdentitiesRepo->GetAllIdentityIds()) {
        const auto identity = Configs::dataManager->subIdentitiesRepo->GetIdentity(identityID);
        if (identity == nullptr) continue;
        identity_->addItem(identity->name, identityID);
    }
    if (group != nullptr) selectByData(identity_, group->identity_id);
}

void GroupPhantomSection::fillPlans(const std::shared_ptr<Configs::Group>& group) const {
    // "Default plan" on its own says nothing about what will actually run, and
    // every group here is on it - so it carries the name of the plan it means.
    const int defaultID = Configs::dataManager->pipelinePlansRepo->DefaultPlanID();
    const auto defaultPlan = Configs::dataManager->pipelinePlansRepo->GetPlan(defaultID);
    plan_->addItem(defaultPlan == nullptr ? QObject::tr("Default plan")
                                          : QObject::tr("Default plan (%1)").arg(defaultPlan->name),
                   kNone);
    for (const int planID : Configs::dataManager->pipelinePlansRepo->GetAllPlanIds()) {
        const auto plan = Configs::dataManager->pipelinePlansRepo->GetPlan(planID);
        if (plan == nullptr) continue;
        plan_->addItem(plan->name, planID);
    }
    if (group != nullptr) selectByData(plan_, group->pipeline_plan_id);
}

void GroupPhantomSection::applyTo(const std::shared_ptr<Configs::Group>& group) const {
    if (group == nullptr) return;
    group->reference_profile_id = currentData(reference_);
    group->identity_id = currentData(identity_);
    group->pipeline_plan_id = currentData(plan_);
    group->recheck_minutes = recheck_->value();

    // v2: per-subscription auto-update schedule. Absent for a group without a
    // URL, and "as everyone else" clears both fields - which is what takes the
    // group back into the global sweep.
    if (autoUpdateMode_ != nullptr) {
        switch (autoUpdateMode_->currentIndex()) {
            case 1:
                group->auto_update_minutes = autoUpdateMinutes_->value();
                group->auto_update_at.clear();
                break;
            case 2:
                group->auto_update_minutes = 0;
                group->auto_update_at = autoUpdateAt_->time().toString(QStringLiteral("HH:mm"));
                break;
            default:
                group->auto_update_minutes = 0;
                group->auto_update_at.clear();
                break;
        }
    }
}
