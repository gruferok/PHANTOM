#include "include/ui/phantom/DialogPipelineReport.h"

#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/Group.h"
#include "include/global/Configs.hpp"
#include "include/global/Utils.hpp"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {
    QString profileName(int profileID) {
        const auto profile = Configs::dataManager->profilesRepo->GetProfile(profileID);
        if (profile == nullptr || profile->outbound == nullptr) {
            return QObject::tr("(profile %1, deleted)").arg(profileID);
        }
        return profile->outbound->DisplayTypeAndName();
    }

    QTableWidgetItem* readOnlyItem(const QString& text) {
        auto* item = new QTableWidgetItem(text);
        item->setFlags(item->flags() & ~Qt::ItemIsEditable);
        return item;
    }
} // namespace

DialogPipelineReport::DialogPipelineReport(const Configs::PipelineReport& report, QWidget* parent)
    : QDialog(parent), report_(report) {
    setWindowTitle(tr("Pipeline report"));
    resize(720, 520);

    auto* layout = new QVBoxLayout(this);

    if (report_.aborted) {
        // v2: with rejects filed as the run goes, "nothing was moved" is only true
        // when nothing had been filed yet - and saying it anyway would be the one
        // sentence in the report that could not be trusted.
        // A guard stop is the run refusing its own result, not a cancel; the
        // banner says which, so the reader knows whether to fix the connection
        // or simply run again.
        QString text;
        if (report_.stoppedByGuard) {
            text = report_.alreadyFiled > 0
                       ? tr("Run stopped: %1 %2 profiles had already been filed and were not put back.")
                             .arg(report_.abortReason)
                             .arg(report_.alreadyFiled)
                       : tr("Run stopped: %1").arg(report_.abortReason);
        } else {
            text = report_.alreadyFiled > 0
                       ? tr("Run cancelled: %1. %2 profiles had already been filed and were not put back.")
                             .arg(report_.abortReason)
                             .arg(report_.alreadyFiled)
                       : tr("Run cancelled: %1. Nothing was moved or deleted.").arg(report_.abortReason);
        }
        auto* banner = new QLabel(text, this);
        banner->setWordWrap(true);
        layout->addWidget(banner);
    }

    auto* summary = new QLabel(
        tr("%1 in · %2 passed · %3 quarantined · %4 moved to the chain group")
            .arg(report_.totalReceived())
            .arg(report_.survivors.size())
            .arg(report_.rejected.size())
            .arg(report_.relocated.size()),
        this);
    layout->addWidget(summary);

    // Where the survivors went, by name. "Passed" alone left the user to guess
    // which of the several groups now holds them - and after a run they are no
    // longer in the group the run started from.
    if (report_.aliveGroupID >= 0 && report_.aliveGroupID != report_.sourceGroupID &&
        !report_.survivors.isEmpty()) {
        if (const auto alive = Configs::dataManager->groupsRepo->GetGroup(report_.aliveGroupID);
            alive != nullptr) {
            auto* destination = new QLabel(tr("Survivors were moved to \"%1\".").arg(alive->name), this);
            destination->setWordWrap(true);
            layout->addWidget(destination);
        }
    }

    auto* stageTable = new QTableWidget(this);
    buildStageTable(stageTable);
    layout->addWidget(stageTable);

    layout->addWidget(new QLabel(tr("Removed profiles and why:"), this));
    rejectedTable_ = new QTableWidget(this);
    buildRejectedTable(rejectedTable_);
    layout->addWidget(rejectedTable_, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    // Only offered when there is somewhere to restore from: with
    // delete_rejected set, the profiles are gone and pretending otherwise
    // would be worse than not offering.
    if (report_.quarantineGroupID >= 0 && !report_.rejected.isEmpty()) {
        auto* restore = buttons->addButton(tr("Restore selected"), QDialogButtonBox::ActionRole);
        connect(restore, &QPushButton::clicked, this, &DialogPipelineReport::restoreSelected);
    }
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

void DialogPipelineReport::buildStageTable(QTableWidget* table) const {
    table->setColumnCount(6);
    table->setHorizontalHeaderLabels(
        {tr("Stage"), tr("In"), tr("Kept"), tr("Removed"), tr("Chained"), tr("Note")});
    table->setRowCount(static_cast<int>(report_.stages.size()));
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    // The note is the column worth reading when a stage decided nothing, so it
    // gets the room rather than the stage name.
    table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
    table->setMaximumHeight(180);

    int row = 0;
    for (const auto& stage : report_.stages) {
        // A stage that never ran has no counts to show, and printing zeroes
        // would read as "it looked at everyone and threw nobody out".
        const auto count = [&stage](int value) {
            return stage.skipped ? QStringLiteral("—") : QString::number(value);
        };
        table->setItem(row, 0, readOnlyItem(stage.displayName));
        table->setItem(row, 1, readOnlyItem(count(stage.received)));
        table->setItem(row, 2, readOnlyItem(count(stage.kept)));
        table->setItem(row, 3, readOnlyItem(count(stage.rejected)));
        table->setItem(row, 4, readOnlyItem(count(stage.relocated)));

        // A stage that ran several checks writes a line per check. The cell gets
        // them joined, so the row stays one line high; the tooltip keeps them
        // apart, which is where they are actually read.
        auto* note = readOnlyItem(QString(stage.note).replace(QLatin1Char('\n'), QStringLiteral(" · ")));
        note->setToolTip(stage.note);
        table->setItem(row, 5, note);
        ++row;
    }
}

void DialogPipelineReport::buildRejectedTable(QTableWidget* table) const {
    // v2: "Where" - quarantine, deleted, and either of those with "blacklisted"
    // beside it. With three reject timings and an optional ban, "removed" on its
    // own no longer says what actually happened to the row.
    table->setColumnCount(3);
    table->setHorizontalHeaderLabels({tr("Profile"), tr("Reason"), tr("Where")});
    table->setRowCount(static_cast<int>(report_.rejected.size()));
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);

    int row = 0;
    for (const int profileID : report_.rejected) {
        auto* nameItem = readOnlyItem(profileName(profileID));
        nameItem->setData(Qt::UserRole, profileID);
        table->setItem(row, 0, nameItem);
        table->setItem(row, 1, readOnlyItem(report_.reasons.value(profileID)));
        // Empty when the run was stopped before this one was filed: it is still in
        // the group it started in, and saying "quarantine" would be wrong.
        table->setItem(row, 2, readOnlyItem(report_.destinations.value(profileID)));
        ++row;
    }
}

void DialogPipelineReport::restoreSelected() {
    auto source = Configs::dataManager->groupsRepo->GetGroup(report_.sourceGroupID);
    auto quarantine = Configs::dataManager->groupsRepo->GetGroup(report_.quarantineGroupID);
    if (source == nullptr || quarantine == nullptr) return;

    QList<int> restored;
    for (const auto* item : rejectedTable_->selectedItems()) {
        if (item->column() != 0) continue;
        const int profileID = item->data(Qt::UserRole).toInt();
        auto profile = Configs::dataManager->profilesRepo->GetProfile(profileID);
        if (profile == nullptr) continue;

        quarantine->RemoveProfile(profileID);
        source->AddProfile(profileID);
        profile->gid = source->id;
        Configs::dataManager->profilesRepo->Save(profile);
        restored.append(profileID);
    }
    if (restored.isEmpty()) return;

    Configs::dataManager->groupsRepo->Save(quarantine);
    Configs::dataManager->groupsRepo->Save(source);

    // Rows for restored profiles would otherwise still offer to restore them a
    // second time, which would move nothing and look broken.
    for (const int profileID : restored) report_.rejected.removeAll(profileID);
    buildRejectedTable(rejectedTable_);
    MW_show_log(tr("[pipeline] Restored %1 profiles from quarantine.").arg(restored.size()));
}
