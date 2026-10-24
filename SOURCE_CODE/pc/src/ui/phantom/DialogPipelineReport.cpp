#include "include/ui/phantom/DialogPipelineReport.h"

#include "include/database/ProfilesRepo.h"
#include "include/database/entities/Group.h"
#include "include/global/Configs.hpp"
#include "include/global/Utils.hpp"

#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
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
        // A guard stop is the run refusing its own result, not a cancel. Either
        // way the non-destructive guarantee is the same and can be stated plainly.
        const QString text = report_.stoppedByGuard
                                 ? tr("Run stopped: %1 No profiles were moved or deleted.")
                                       .arg(report_.abortReason)
                                 : tr("Run cancelled: %1. No profiles were moved or deleted.")
                                       .arg(report_.abortReason);
        auto* banner = new QLabel(text, this);
        banner->setWordWrap(true);
        layout->addWidget(banner);
    }

    auto* summary = new QLabel(
        tr("%1 in · %2 passed · %3 failed · %4 rescued through the reference")
            .arg(report_.totalReceived())
            .arg(report_.survivors.size())
            .arg(report_.rejected.size())
            .arg(report_.relocated.size()),
        this);
    layout->addWidget(summary);

    auto* stageTable = new QTableWidget(this);
    buildStageTable(stageTable);
    layout->addWidget(stageTable);

    layout->addWidget(new QLabel(tr("Failed profiles and why (all kept in place):"), this));
    rejectedTable_ = new QTableWidget(this);
    buildRejectedTable(rejectedTable_);
    layout->addWidget(rejectedTable_, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

void DialogPipelineReport::buildStageTable(QTableWidget* table) const {
    table->setColumnCount(6);
    table->setHorizontalHeaderLabels(
        {tr("Stage"), tr("In"), tr("Kept"), tr("Failed"), tr("Rescued"), tr("Note")});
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
    table->setHorizontalHeaderLabels({tr("Profile"), tr("Reason"), tr("Disposition")});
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
