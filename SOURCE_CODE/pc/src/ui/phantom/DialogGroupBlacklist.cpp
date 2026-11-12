// v2: subscription blacklist

#include "include/ui/phantom/DialogGroupBlacklist.h"

#include "include/database/BlacklistRepo.h"
#include "include/database/entities/Group.h"
#include "include/global/Configs.hpp"
#include "include/global/Utils.hpp"
#include "include/ui/group/GroupOps.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace Configs;

namespace {
    enum Column { ColName = 0, ColAddress, ColType, ColReason, ColSource, ColAdded, ColCount };

    QTableWidgetItem* readOnlyItem(const QString& text) {
        auto* item = new QTableWidgetItem(text);
        item->setFlags(item->flags() & ~Qt::ItemIsEditable);
        return item;
    }
} // namespace

DialogGroupBlacklist::DialogGroupBlacklist(const std::shared_ptr<Group>& group, QWidget* parent)
    : QDialog(parent), group_(group) {
    setWindowTitle(group == nullptr ? tr("Subscription blacklist")
                                    : tr("Blacklist of \"%1\"").arg(group->name));
    resize(760, 480);
    buildUi();
    reload();
}

void DialogGroupBlacklist::buildUi() {
    auto* layout = new QVBoxLayout(this);

    auto* filterRow = new QHBoxLayout();
    filterRow->addWidget(new QLabel(tr("Filter:"), this));
    filter_ = new QLineEdit(this);
    filter_->setPlaceholderText(tr("name, address, reason or source"));
    filterRow->addWidget(filter_, 1);
    count_ = new QLabel(this);
    filterRow->addWidget(count_);
    layout->addLayout(filterRow);

    table_ = new QTableWidget(this);
    table_->setColumnCount(ColCount);
    table_->setHorizontalHeaderLabels(
        {tr("Name"), tr("Address"), tr("Type"), tr("Reason"), tr("Source"), tr("Added")});
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setSortingEnabled(true);
    table_->verticalHeader()->setVisible(false);
    table_->horizontalHeader()->setSectionResizeMode(ColName, QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(ColReason, QHeaderView::Stretch);
    layout->addWidget(table_, 1);

    auto* note = new QLabel(
        tr("Taking a server off this list does not bring it back; it will arrive with the next "
           "update, if the provider still offers it."),
        this);
    note->setWordWrap(true);
    note->setEnabled(false);
    layout->addWidget(note);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* removeButton = buttons->addButton(tr("Remove from list"), QDialogButtonBox::ActionRole);
    auto* clearButton = buttons->addButton(tr("Clear"), QDialogButtonBox::ActionRole);
    auto* createButton = buttons->addButton(tr("Create group"), QDialogButtonBox::ActionRole);
    auto* copyButton = buttons->addButton(tr("Copy addresses"), QDialogButtonBox::ActionRole);
    connect(removeButton, &QPushButton::clicked, this, &DialogGroupBlacklist::removeSelected);
    connect(clearButton, &QPushButton::clicked, this, &DialogGroupBlacklist::clearAll);
    connect(createButton, &QPushButton::clicked, this, &DialogGroupBlacklist::createGroup);
    connect(copyButton, &QPushButton::clicked, this, &DialogGroupBlacklist::copyAddresses);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    connect(filter_, &QLineEdit::textChanged, this, [this] { applyFilter(); });
}

void DialogGroupBlacklist::reload() {
    if (group_ == nullptr) return;
    const auto entries = dataManager->blacklistRepo->List(group_->id);

    // Sorting is switched off while the rows are written: with it on, each
    // insertion re-sorts and the row index the next setItem uses is no longer
    // the row it just filled.
    table_->setSortingEnabled(false);
    table_->setRowCount(static_cast<int>(entries.size()));
    int row = 0;
    for (const auto& entry : entries) {
        auto* nameItem = readOnlyItem(entry.name.isEmpty() ? tr("(unnamed)") : entry.name);
        nameItem->setData(Qt::UserRole, entry.id);
        nameItem->setToolTip(entry.identity_key);
        table_->setItem(row, ColName, nameItem);
        table_->setItem(row, ColAddress, readOnlyItem(entry.address));
        table_->setItem(row, ColType, readOnlyItem(entry.type));
        table_->setItem(row, ColReason, readOnlyItem(entry.reason));
        table_->setItem(row, ColSource, readOnlyItem(entry.source));

        // A fixed year-first format rather than the locale's, so that the text
        // sort QTableWidgetItem does on this column is also the time order.
        auto* addedItem = readOnlyItem(
            entry.added_at == 0
                ? QString()
                : QDateTime::fromSecsSinceEpoch(entry.added_at).toString(QStringLiteral("yyyy-MM-dd HH:mm")));
        table_->setItem(row, ColAdded, addedItem);
        ++row;
    }
    table_->setSortingEnabled(true);
    count_->setText(tr("%1 entries").arg(entries.size()));
    applyFilter();
}

void DialogGroupBlacklist::applyFilter() const {
    const auto needle = filter_->text().trimmed();
    for (int row = 0; row < table_->rowCount(); ++row) {
        if (needle.isEmpty()) {
            table_->setRowHidden(row, false);
            continue;
        }
        bool match = false;
        for (const int column : {ColName, ColAddress, ColType, ColReason, ColSource}) {
            const auto* item = table_->item(row, column);
            if (item != nullptr && item->text().contains(needle, Qt::CaseInsensitive)) {
                match = true;
                break;
            }
        }
        table_->setRowHidden(row, !match);
    }
}

void DialogGroupBlacklist::removeSelected() {
    QList<int> ids;
    for (const auto* item : table_->selectedItems()) {
        if (item->column() != ColName) continue;
        ids << item->data(Qt::UserRole).toInt();
    }
    if (ids.isEmpty()) return;
    dataManager->blacklistRepo->Remove(ids);
    reload();
}

void DialogGroupBlacklist::clearAll() {
    if (group_ == nullptr) return;
    if (UI::GroupOps::ClearBlacklist(group_->id, this)) {
        reload();
    }
}

void DialogGroupBlacklist::createGroup() {
    if (group_ == nullptr) return;
    UI::GroupOps::CreateFromBlacklist(group_->id, this);
}

void DialogGroupBlacklist::copyAddresses() const {
    QStringList addresses;
    QSet<QString> seen;
    for (int row = 0; row < table_->rowCount(); ++row) {
        if (table_->isRowHidden(row)) continue;
        const auto* item = table_->item(row, ColAddress);
        if (item == nullptr || item->text().isEmpty()) continue;
        if (seen.contains(item->text())) continue;
        seen.insert(item->text());
        addresses << item->text();
    }
    if (addresses.isEmpty()) return;
    QApplication::clipboard()->setText(addresses.join(QStringLiteral("\n")));
}
