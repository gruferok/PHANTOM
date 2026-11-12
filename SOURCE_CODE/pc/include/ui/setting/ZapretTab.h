#pragma once

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

// "Zapret" tab of the routing window.
//
// Zapret is a way of delivering traffic, not a routing rule, so it sits next to Warp rather than
// among the rules. What belongs to routing — "this domain goes through zapret" — is a rule with
// the zapret outbound, and this tab only shows that those hosts are included.
//
// Settings are written straight through to the repository as they change (the routing window has
// no per-tab apply), and the running process is re-synced when something that affects it changes.
class ZapretTab : public QWidget {
    Q_OBJECT

public:
    explicit ZapretTab(QWidget* parent = nullptr);

    // Persist the text fields that are not saved on every keystroke (host list, ports).
    void Save();

private:
    QCheckBox* enableCheck = nullptr;
    QLabel* stateLabel = nullptr;
    QLabel* binariesLabel = nullptr;
    QPushButton* downloadBtn = nullptr;
    QComboBox* strategyCombo = nullptr;
    QLabel* strategyNote = nullptr;
    QPushButton* probeBtn = nullptr;
    QLineEdit* probeHost = nullptr;
    QPlainTextEdit* userHosts = nullptr;
    QCheckBox* autoListCheck = nullptr;
    QListWidget* remoteLists = nullptr;
    QLineEdit* newListUrl = nullptr;
    QLineEdit* portsTcp = nullptr;
    QLineEdit* portsUdp = nullptr;
    QLabel* excludedLabel = nullptr;
    QPlainTextEdit* probeLog = nullptr;

    bool busy = false;

    void refreshState();
    void loadUserHosts();
    void saveUserHosts();
    void reloadRemoteLists();
    void updateRemoteList(const QString& url);
    void startProbe();
    void applyAndRestart();
};
