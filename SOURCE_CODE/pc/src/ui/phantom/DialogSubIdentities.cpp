#include "include/ui/phantom/DialogSubIdentities.h"

#include "include/database/SubIdentitiesRepo.h"
#include "include/database/entities/SubIdentity.h"
#include "include/global/Configs.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace Configs;

namespace {
    // Row order of the mode combo, kept in step with FieldMode.
    int modeIndex(FieldMode mode) { return static_cast<int>(mode); }

    FieldMode modeFromIndex(int index) {
        if (index == static_cast<int>(FieldMode::Omit)) return FieldMode::Omit;
        if (index == static_cast<int>(FieldMode::Custom)) return FieldMode::Custom;
        return FieldMode::Inherit;
    }

    void configurePairTable(QTableWidget* table, const QString& keyHeader) {
        table->setColumnCount(2);
        table->setHorizontalHeaderLabels({keyHeader, QObject::tr("Value")});
        table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        table->verticalHeader()->setVisible(false);
        table->setMinimumHeight(110);
    }
} // namespace

DialogSubIdentities::DialogSubIdentities(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Client identities"));
    resize(820, 620);
    buildUi();
    reloadList();
}

DialogSubIdentities::FieldEditor DialogSubIdentities::makeField(const QString& inheritLabel) {
    FieldEditor editor;
    editor.mode = new QComboBox(this);
    editor.mode->addItem(inheritLabel, modeIndex(FieldMode::Inherit));
    editor.mode->addItem(tr("Send nothing"), modeIndex(FieldMode::Omit));
    editor.mode->addItem(tr("Custom value"), modeIndex(FieldMode::Custom));

    editor.value = new QLineEdit(this);
    // The box is only meaningful for a custom value; leaving it live in the
    // other modes invites people to type something that will never be sent.
    connect(editor.mode, &QComboBox::currentIndexChanged, editor.value, [editor](int index) {
        editor.value->setEnabled(modeFromIndex(index) == FieldMode::Custom);
    });
    editor.value->setEnabled(false);
    return editor;
}

void DialogSubIdentities::buildUi() {
    auto* root = new QHBoxLayout(this);

    auto* leftColumn = new QVBoxLayout();
    list_ = new QListWidget(this);
    leftColumn->addWidget(list_, 1);

    auto* listButtons = new QHBoxLayout();
    auto* addButton = new QPushButton(tr("New"), this);
    auto* cloneButton = new QPushButton(tr("Clone"), this);
    auto* removeButton = new QPushButton(tr("Delete"), this);
    listButtons->addWidget(addButton);
    listButtons->addWidget(cloneButton);
    listButtons->addWidget(removeButton);
    leftColumn->addLayout(listButtons);
    root->addLayout(leftColumn, 1);

    auto* rightColumn = new QVBoxLayout();

    auto* identityBox = new QGroupBox(tr("Identity"), this);
    auto* form = new QFormLayout(identityBox);
    name_ = new QLineEdit(this);
    form->addRow(tr("Name"), name_);

    const auto addFieldRow = [&](const QString& label, FieldEditor& editor, const QString& inheritLabel) {
        editor = makeField(inheritLabel);
        auto* row = new QHBoxLayout();
        row->addWidget(editor.mode);
        row->addWidget(editor.value, 1);
        form->addRow(label, row);
    };

    addFieldRow(tr("User-Agent"), userAgent_, tr("Inherit global"));
    addFieldRow(tr("HWID"), hwid_, tr("Inherit this machine"));
    addFieldRow(tr("Device OS"), os_, tr("Inherit this machine"));
    addFieldRow(tr("OS version"), osVersion_, tr("Inherit this machine"));
    addFieldRow(tr("Device model"), model_, tr("Inherit this machine"));

    auto* hwidRow = new QHBoxLayout();
    hwidShape_ = new QComboBox(this);
    hwidShape_->addItem(tr("GUID"), "guid");
    hwidShape_->addItem(tr("Android ID"), "android");
    hwidShape_->addItem(tr("IMEI"), "imei");
    auto* generateButton = new QPushButton(tr("Generate HWID"), this);
    hwidRow->addWidget(hwidShape_);
    hwidRow->addWidget(generateButton);
    hwidRow->addStretch();
    form->addRow(QString(), hwidRow);

    auto* note = new QLabel(
        tr("A generated HWID is stored with the subscription and reused on every refresh. "
           "A panel that sees a new device on each request bans faster than one that sees none."),
        this);
    note->setWordWrap(true);
    note->setEnabled(false);
    form->addRow(QString(), note);

    rightColumn->addWidget(identityBox);

    auto* headersBox = new QGroupBox(tr("Extra request headers"), this);
    auto* headersLayout = new QVBoxLayout(headersBox);
    headers_ = new QTableWidget(this);
    configurePairTable(headers_, tr("Header"));
    headersLayout->addWidget(headers_);
    rightColumn->addWidget(headersBox);

    auto* paramsBox = new QGroupBox(tr("Extra URL parameters"), this);
    auto* paramsLayout = new QVBoxLayout(paramsBox);
    params_ = new QTableWidget(this);
    configurePairTable(params_, tr("Parameter"));
    paramsLayout->addWidget(params_);
    rightColumn->addWidget(paramsBox);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, [this] {
        commitCurrent();
        accept();
    });
    rightColumn->addWidget(buttons);
    root->addLayout(rightColumn, 2);

    connect(addButton, &QPushButton::clicked, this, &DialogSubIdentities::addIdentity);
    connect(cloneButton, &QPushButton::clicked, this, &DialogSubIdentities::cloneIdentity);
    connect(removeButton, &QPushButton::clicked, this, &DialogSubIdentities::removeIdentity);
    connect(generateButton, &QPushButton::clicked, this, &DialogSubIdentities::generateHwid);

    connect(list_, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem* now, QListWidgetItem* before) {
                // Switching away saves first: an editor that loses typing when
                // you click the next row is worse than no editor.
                if (before != nullptr) commitCurrent();
                if (now == nullptr) return;
                loadInto(dataManager->subIdentitiesRepo->GetIdentity(now->data(Qt::UserRole).toInt()));
            });
}

void DialogSubIdentities::reloadList(int selectId) {
    list_->blockSignals(true);
    list_->clear();
    for (const int identityID : dataManager->subIdentitiesRepo->GetAllIdentityIds()) {
        const auto identity = dataManager->subIdentitiesRepo->GetIdentity(identityID);
        if (identity == nullptr) continue;
        auto* item = new QListWidgetItem(identity->name, list_);
        item->setData(Qt::UserRole, identityID);
    }
    list_->blockSignals(false);

    if (list_->count() == 0) {
        current_.reset();
        return;
    }
    int row = 0;
    if (selectId >= 0) {
        for (int i = 0; i < list_->count(); ++i) {
            if (list_->item(i)->data(Qt::UserRole).toInt() == selectId) { row = i; break; }
        }
    }
    list_->setCurrentRow(row);
}

void DialogSubIdentities::applyField(const FieldEditor& editor, const IdentityField& field) {
    editor.mode->setCurrentIndex(modeIndex(field.mode));
    editor.value->setText(field.value);
    editor.value->setEnabled(field.mode == FieldMode::Custom);
}

IdentityField DialogSubIdentities::readField(const FieldEditor& editor) {
    IdentityField field;
    field.mode = modeFromIndex(editor.mode->currentIndex());
    field.value = editor.value->text().trimmed();
    return field;
}

void DialogSubIdentities::fillPairTable(QTableWidget* table, const QList<QPair<QString, QString>>& pairs) {
    // One spare row so there is always somewhere to type the next entry.
    table->setRowCount(static_cast<int>(pairs.size()) + 1);
    int row = 0;
    for (const auto& [key, value] : pairs) {
        table->setItem(row, 0, new QTableWidgetItem(key));
        table->setItem(row, 1, new QTableWidgetItem(value));
        ++row;
    }
    table->setItem(row, 0, new QTableWidgetItem());
    table->setItem(row, 1, new QTableWidgetItem());
}

QList<QPair<QString, QString>> DialogSubIdentities::readPairTable(const QTableWidget* table) {
    QList<QPair<QString, QString>> pairs;
    for (int row = 0; row < table->rowCount(); ++row) {
        const auto* keyItem = table->item(row, 0);
        if (keyItem == nullptr) continue;
        const QString key = keyItem->text().trimmed();
        if (key.isEmpty()) continue;
        const auto* valueItem = table->item(row, 1);
        pairs.append({key, valueItem == nullptr ? QString() : valueItem->text().trimmed()});
    }
    return pairs;
}

void DialogSubIdentities::loadInto(const std::shared_ptr<SubIdentity>& identity) {
    current_ = identity;
    const bool has = identity != nullptr;
    if (!has) return;

    name_->setText(identity->name);
    applyField(userAgent_, identity->user_agent);
    applyField(hwid_, identity->hwid);
    applyField(os_, identity->os);
    applyField(osVersion_, identity->os_version);
    applyField(model_, identity->model);
    fillPairTable(headers_, identity->extra_headers);
    fillPairTable(params_, identity->url_params);
}

void DialogSubIdentities::commitCurrent() {
    if (current_ == nullptr) return;
    current_->name = name_->text().trimmed();
    if (current_->name.isEmpty()) current_->name = tr("Unnamed");
    current_->user_agent = readField(userAgent_);
    current_->hwid = readField(hwid_);
    current_->os = readField(os_);
    current_->os_version = readField(osVersion_);
    current_->model = readField(model_);
    current_->extra_headers = readPairTable(headers_);
    current_->url_params = readPairTable(params_);
    dataManager->subIdentitiesRepo->Save(current_);
}

void DialogSubIdentities::addIdentity() {
    commitCurrent();
    auto identity = SubIdentitiesRepo::NewIdentity();
    identity->name = tr("New identity");
    if (!dataManager->subIdentitiesRepo->AddIdentity(identity)) return;
    reloadList(identity->id);
}

void DialogSubIdentities::cloneIdentity() {
    commitCurrent();
    if (current_ == nullptr) return;
    auto copy = SubIdentitiesRepo::NewIdentity();
    *copy = *current_;
    copy->id = -1;
    // A clone is a hand-made identity, not another copy of the shipped preset:
    // keeping the preset key would make two rows look like the same thing.
    copy->preset.clear();
    copy->name = tr("%1 (copy)").arg(current_->name);
    if (!dataManager->subIdentitiesRepo->AddIdentity(copy)) return;
    reloadList(copy->id);
}

void DialogSubIdentities::removeIdentity() {
    if (current_ == nullptr) return;
    const int id = current_->id;
    current_.reset();
    dataManager->subIdentitiesRepo->DeleteIdentity(id);
    reloadList();
}

void DialogSubIdentities::generateHwid() {
    const QString shape = hwidShape_->currentData().toString();
    hwid_.mode->setCurrentIndex(modeIndex(FieldMode::Custom));
    hwid_.value->setEnabled(true);
    hwid_.value->setText(SubIdentitiesRepo::GenerateHwid(shape));
}
