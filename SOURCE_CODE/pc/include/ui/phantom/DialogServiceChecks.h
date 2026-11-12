#pragma once

#include <QDialog>
#include <atomic>
#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace Configs {
    class ServiceCheck;
    struct CheckRule;
}

namespace Configs_network {
    struct HTTPResponse;
}

// Editor for the service-reachability probes. Rules live in data, so a provider
// rewording its error is repaired here rather than by shipping a build - which
// is the whole reason checks are not hard-coded.
class DialogServiceChecks : public QDialog {
    Q_OBJECT

public:
    explicit DialogServiceChecks(QWidget* parent = nullptr);

private:
    void buildUi();
    void reloadList(int selectId = -1);
    void loadInto(const std::shared_ptr<Configs::ServiceCheck>& check);
    void commitCurrent();
    void addCheck();
    void cloneCheck();
    void removeCheck();
    void restoreBuiltin();
    void testNow();
    // The HTTP half of testNow, once any browser session has been resolved.
    // Runs on a worker thread: the request blocks for as long as the service
    // takes (its transfer timeout is ten seconds), and a preview that freezes
    // the dialog for that long is a preview nobody can cancel.
    void probeCheck(const std::shared_ptr<Configs::ServiceCheck>& probed);
    // The UI half: evaluates the fetched answer against the check's rules and
    // puts the verdict on the label. Runs on the UI thread.
    void showTestResult(const std::shared_ptr<Configs::ServiceCheck>& probed,
                        const Configs_network::HTTPResponse& response);
    // The PHANTOM browser: global settings and the manual login button.
    void loadBrowserSettings() const;
    void saveBrowserSettings() const;
    void openBrowserForLogin();

    // Fills the watchdog combo from the current list of checks and selects the
    // stored one. Called after every reload, because a check the watchdog points
    // at can be renamed or deleted from this very dialog.
    void reloadWatchdog() const;
    void saveWatchdog() const;

    void buildRuleRow(int row, const Configs::CheckRule& rule);
    void fillRules(const std::shared_ptr<Configs::ServiceCheck>& check);
    void readRules(const std::shared_ptr<Configs::ServiceCheck>& check) const;

    // Keeps one empty row at the bottom, so a second rule can be written
    // without reopening the dialog.
    void ensureSpareRule();

    // Says out loud what verdicts the rules as written can actually produce. A
    // check whose positive rule is missing looks perfectly healthy in this
    // table and silently never approves anything.
    void refreshCoverage();

public slots:
    // Overridden so Esc and the window close button save like the Close button
    // does. QDialogButtonBox::rejected is not emitted by either of them.
    void reject() override;

private:

    void fillHeaders(const std::shared_ptr<Configs::ServiceCheck>& check) const;
    void readHeaders(const std::shared_ptr<Configs::ServiceCheck>& check) const;
    // Keeps one blank row at the bottom so there is always somewhere to type
    // the next header.
    void ensureSpareHeader();

    QListWidget* list_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLineEdit* url_ = nullptr;
    QComboBox* method_ = nullptr;
    QComboBox* defaultVerdict_ = nullptr;
    QSpinBox* timeout_ = nullptr;
    // A Google browser session for backends that refuse API keys; empty for
    // every ordinary check.
    QLineEdit* authSapisid_ = nullptr;
    QLineEdit* authOrigin_ = nullptr;
    QLineEdit* body_ = nullptr;
    QCheckBox* browserSession_ = nullptr;
    QLineEdit* browserPath_ = nullptr;
    QLineEdit* browserProfile_ = nullptr;
    QSpinBox* browserPort_ = nullptr;
    QSpinBox* loginTimeout_ = nullptr;
    QPushButton* testButton_ = nullptr;
    // Set when the dialog closes, so a "test now" waiting for a login gives up.
    std::shared_ptr<std::atomic<bool>> testCancel_ = std::make_shared<std::atomic<bool>>(false);
    QTableWidget* headers_ = nullptr;
    QTableWidget* rules_ = nullptr;
    QPushButton* restoreButton_ = nullptr;
    QLabel* coverage_ = nullptr;
    QLabel* testResult_ = nullptr;
    QComboBox* watchdogCheck_ = nullptr;
    QSpinBox* watchdogInterval_ = nullptr;

    std::shared_ptr<Configs::ServiceCheck> current_;
};
