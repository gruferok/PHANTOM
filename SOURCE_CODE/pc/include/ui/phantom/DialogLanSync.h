#pragma once

#include <QDialog>
#include <QList>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;

namespace Sync {
    class LanSyncService;
}

// "Sync over the local network": shows what this device offers and what is on
// the network, and drives one pull or push at a time.
//
// The dialog owns no transport of its own — it is handed a service that MainWindow
// keeps, because the same service also has to answer the phone when no dialog is
// open (that is what "the other device starts the sync" means). Everything here is
// presentation and the wiring of two buttons.
class DialogLanSync : public QDialog {
    Q_OBJECT

public:
    // `service` must outlive the dialog; it is started by its owner, not here.
    explicit DialogLanSync(Sync::LanSyncService* service, QWidget* parent = nullptr);

private:
    void buildUi();
    void refreshPeers();
    void refreshPairing();
    void appendLog(const QString& line);
    void onTransferFinished(const QString& peerId, bool ok, const QString& summary);
    [[nodiscard]] QString selectedPeerId() const;
    void pullSelected();
    void pushSelected();
    void addManualPeer();

    Sync::LanSyncService* service_;

    QLineEdit* name_ = nullptr;
    QLabel* code_ = nullptr;
    QLabel* window_ = nullptr;
    QPushButton* allow_ = nullptr;
    QPushButton* newCode_ = nullptr;

    QTableWidget* peers_ = nullptr;
    QPushButton* pull_ = nullptr;
    QPushButton* push_ = nullptr;
    QLineEdit* remoteCode_ = nullptr;
    QLineEdit* manualAddress_ = nullptr;

    QPlainTextEdit* log_ = nullptr;
    // Outcome per peer, so the table can show the last result without the log
    // being the only place it is written.
    QList<QPair<QString, QString>> results_;
};
