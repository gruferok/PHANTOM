#include "include/ui/phantom/DialogLanSync.h"

#include "include/global/Utils.hpp"
#include "include/sync/LanSyncService.h"

#include <QAbstractItemView>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFont>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {
    constexpr int kAllowSeconds = 120;

    // Translated in this dialog's own context rather than QObject's: the strings
    // live in the `DialogLanSync` block of res/translations/ru_RU.ts, next to the
    // rest of the dialog's text.
    QString platformLabel(const QString& platform) {
        if (platform == QLatin1String("android")) return QCoreApplication::translate("DialogLanSync", "phone");
        if (platform == QLatin1String("pc")) return QCoreApplication::translate("DialogLanSync", "PC");
        if (platform == QLatin1String("manual"))
            return QCoreApplication::translate("DialogLanSync", "added by address");
        return platform;
    }
} // namespace

DialogLanSync::DialogLanSync(Sync::LanSyncService* service, QWidget* parent)
    : QDialog(parent), service_(service) {
    setWindowTitle(tr("Sync over the local network"));
    resize(720, 620);

    buildUi();

    connect(service_, &Sync::LanSyncService::peersChanged, this, &DialogLanSync::refreshPeers);
    connect(service_, &Sync::LanSyncService::pairingWindowChanged, this,
            [this](bool) { refreshPairing(); });
    connect(service_, &Sync::LanSyncService::info, this, &DialogLanSync::appendLog);
    connect(service_, &Sync::LanSyncService::transferFinished, this,
            &DialogLanSync::onTransferFinished);

    // Everything the dialog shows starts from the service's own state, so opening
    // it twice never shows a stale list.
    name_->setText(service_->deviceName());
    refreshPeers();
    refreshPairing();
}

void DialogLanSync::buildUi() {
    auto* layout = new QVBoxLayout(this);

    // --- this device -------------------------------------------------------
    auto* self = new QGroupBox(tr("This device"), this);
    auto* selfLayout = new QFormLayout(self);

    name_ = new QLineEdit(self);
    name_->setMaxLength(64);
    name_->setToolTip(tr("The name the other device shows in its list."));
    connect(name_, &QLineEdit::textEdited, this, [this](const QString& text) {
        service_->setDeviceName(text);
    });
    selfLayout->addRow(tr("Name"), name_);

    auto* codeRow = new QWidget(self);
    auto* codeLayout = new QHBoxLayout(codeRow);
    codeLayout->setContentsMargins(0, 0, 0, 0);
    code_ = new QLabel(codeRow);
    QFont codeFont = code_->font();
    codeFont.setPointSize(codeFont.pointSize() + 6);
    codeFont.setLetterSpacing(QFont::AbsoluteSpacing, 3);
    code_->setFont(codeFont);
    codeLayout->addWidget(code_);
    newCode_ = new QPushButton(tr("New code"), codeRow);
    connect(newCode_, &QPushButton::clicked, this, [this] {
        service_->regenerateCode();
        code_->setText(service_->pairingCode());
    });
    codeLayout->addWidget(newCode_);
    codeLayout->addStretch();
    selfLayout->addRow(tr("Code the other device enters"), codeRow);

    auto* allowRow = new QWidget(self);
    auto* allowLayout = new QHBoxLayout(allowRow);
    allowLayout->setContentsMargins(0, 0, 0, 0);
    allow_ = new QPushButton(tr("Allow sync for 2 minutes"), allowRow);
    allow_->setToolTip(tr("Lets any device on this network sync with this one for two minutes, "
                          "without either side typing a code. Closes on its own."));
    connect(allow_, &QPushButton::clicked, this, [this] {
        service_->openPairingWindow(kAllowSeconds);
        refreshPairing();
    });
    allowLayout->addWidget(allow_);
    window_ = new QLabel(allowRow);
    allowLayout->addWidget(window_);
    allowLayout->addStretch();
    selfLayout->addRow(tr("Or"), allowRow);

    layout->addWidget(self);

    // --- peers -------------------------------------------------------------
    auto* peersBox = new QGroupBox(tr("Devices on this network"), this);
    auto* peersLayout = new QVBoxLayout(peersBox);

    peers_ = new QTableWidget(0, 4, peersBox);
    peers_->setHorizontalHeaderLabels({tr("Name"), tr("Device"), tr("Address"), tr("Last result")});
    peers_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    peers_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    peers_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    peers_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    peers_->setSelectionBehavior(QAbstractItemView::SelectRows);
    peers_->setSelectionMode(QAbstractItemView::SingleSelection);
    peers_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    connect(peers_, &QTableWidget::itemSelectionChanged, this, [this] {
        const bool hasPeer = !selectedPeerId().isEmpty();
        pull_->setEnabled(hasPeer);
        push_->setEnabled(hasPeer);
    });
    peersLayout->addWidget(peers_);

    auto* remoteRow = new QWidget(peersBox);
    auto* remoteLayout = new QHBoxLayout(remoteRow);
    remoteLayout->setContentsMargins(0, 0, 0, 0);
    remoteCode_ = new QLineEdit(remoteRow);
    remoteCode_->setPlaceholderText(tr("That device's code"));
    remoteCode_->setMaxLength(12);
    connect(remoteCode_, &QLineEdit::textChanged, this, [this](const QString& text) {
        service_->setRemoteCode(text);
    });
    remoteLayout->addWidget(new QLabel(tr("Code shown on that device:"), remoteRow));
    remoteLayout->addWidget(remoteCode_);
    peersLayout->addWidget(remoteRow);

    auto* buttons = new QHBoxLayout();
    pull_ = new QPushButton(tr("Get from that device"), peersBox);
    push_ = new QPushButton(tr("Send to that device"), peersBox);
    pull_->setEnabled(false);
    push_->setEnabled(false);
    pull_->setToolTip(tr("Add what that device has to this one: matching subscriptions (by URL), "
                         "route profiles and checks (by name) are updated, everything else is "
                         "added, and nothing is ever deleted."));
    push_->setToolTip(tr("Send this device's subscriptions, route profiles and checks to that "
                         "device, which merges them the same way."));
    connect(pull_, &QPushButton::clicked, this, &DialogLanSync::pullSelected);
    connect(push_, &QPushButton::clicked, this, &DialogLanSync::pushSelected);
    buttons->addWidget(pull_);
    buttons->addWidget(push_);
    buttons->addStretch();
    peersLayout->addLayout(buttons);

    auto* manualRow = new QHBoxLayout();
    manualAddress_ = new QLineEdit(peersBox);
    manualAddress_->setPlaceholderText(tr("address:port, for a network that blocks discovery"));
    manualRow->addWidget(manualAddress_);
    auto* addManual = new QPushButton(tr("Add by address"), peersBox);
    connect(addManual, &QPushButton::clicked, this, &DialogLanSync::addManualPeer);
    manualRow->addWidget(addManual);
    peersLayout->addLayout(manualRow);

    layout->addWidget(peersBox, 1);

    // --- log ---------------------------------------------------------------
    log_ = new QPlainTextEdit(this);
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(500);
    log_->setPlaceholderText(tr("What happened, in order."));
    layout->addWidget(log_, 1);

    auto* closeBox = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(closeBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(closeBox);
}

void DialogLanSync::appendLog(const QString& line) {
    log_->appendPlainText(QStringLiteral("%1  %2")
                              .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")),
                                   line));
    log_->verticalScrollBar()->setValue(log_->verticalScrollBar()->maximum());
}

void DialogLanSync::refreshPairing() {
    const bool open = service_->pairingWindowOpen();
    allow_->setEnabled(!open);
    window_->setText(open ? tr("open, %1 s left").arg(service_->pairingWindowSecondsLeft()) : QString());
    code_->setText(service_->pairingCode());
}

QString DialogLanSync::selectedPeerId() const {
    const auto rows = peers_->selectionModel() != nullptr ? peers_->selectionModel()->selectedRows()
                                                          : QModelIndexList();
    if (rows.isEmpty()) return {};
    const auto* item = peers_->item(rows.first().row(), 0);
    return item != nullptr ? item->data(Qt::UserRole).toString() : QString();
}

void DialogLanSync::refreshPeers() {
    const auto previous = selectedPeerId();
    const auto peers = service_->peers();

    peers_->setRowCount(static_cast<int>(peers.size()));
    for (int row = 0; row < peers.size(); ++row) {
        const auto& peer = peers.at(row);
        auto* name = new QTableWidgetItem(peer.name);
        name->setData(Qt::UserRole, peer.id);
        peers_->setItem(row, 0, name);
        peers_->setItem(row, 1, new QTableWidgetItem(platformLabel(peer.platform)));
        peers_->setItem(row, 2, new QTableWidgetItem(QStringLiteral("%1:%2").arg(peer.host).arg(peer.port)));

        QString last;
        for (const auto& entry : results_) {
            if (entry.first == peer.id) last = entry.second;
        }
        peers_->setItem(row, 3, new QTableWidgetItem(last));

        if (!previous.isEmpty() && peer.id == previous) peers_->selectRow(row);
    }

    if (selectedPeerId().isEmpty()) {
        pull_->setEnabled(false);
        push_->setEnabled(false);
    }
}

void DialogLanSync::pullSelected() {
    const auto peerId = selectedPeerId();
    if (peerId.isEmpty()) return;
    service_->pull(peerId);
}

void DialogLanSync::pushSelected() {
    const auto peerId = selectedPeerId();
    if (peerId.isEmpty()) return;
    service_->push(peerId);
}

void DialogLanSync::addManualPeer() {
    const auto text = manualAddress_->text().trimmed();
    if (text.isEmpty()) return;

    // "host:port"; the port is not optional here, because there is nothing on the
    // network to ask for it.
    const auto colon = text.lastIndexOf(QLatin1Char(':'));
    if (colon <= 0) {
        MessageBoxWarning(windowTitle(), tr("Enter the address as host:port, for example 192.168.1.5:41234."));
        return;
    }
    bool ok = false;
    const int port = text.mid(colon + 1).toInt(&ok);
    if (!ok || port <= 0 || port > 65535) {
        MessageBoxWarning(windowTitle(), tr("That is not a valid port."));
        return;
    }
    const auto host = text.left(colon);
    const auto id = service_->addPeerByAddress(host, static_cast<quint16>(port));
    if (id.isEmpty()) {
        MessageBoxWarning(windowTitle(), tr("That is not a valid address."));
        return;
    }
    manualAddress_->clear();
}

void DialogLanSync::onTransferFinished(const QString& peerId, const bool ok, const QString& summary) {
    QString line = summary;
    if (!ok) line = tr("Failed: %1").arg(summary);
    // One line per device: the last result is what the table shows, and a pile of
    // them would only hide it.
    for (int i = results_.size() - 1; i >= 0; --i) {
        if (results_.at(i).first == peerId) results_.removeAt(i);
    }
    results_.append({peerId, line + QStringLiteral("  ") +
                                 QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"))});
    refreshPeers();
}
