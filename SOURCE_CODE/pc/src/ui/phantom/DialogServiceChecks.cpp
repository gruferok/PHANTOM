#include "include/ui/phantom/DialogServiceChecks.h"

#include "include/database/ServiceChecksRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/entities/ServiceCheck.h"
#include "include/global/Configs.hpp"
#include "include/global/HTTPRequestHelper.hpp"
#include "include/global/Utils.hpp"
#include "include/testing/BrowserSession.h"

#include <QCheckBox>
#include <QComboBox>
#include <QPointer>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace Configs;

namespace {
    // Spare row so there is always somewhere to add the next rule.
    constexpr int kSpareRows = 1;

    void addVerdicts(QComboBox* combo) {
        combo->addItem(QObject::tr("OK"), Verdict::Ok);
        combo->addItem(QObject::tr("Region blocked"), Verdict::RegionBlocked);
        combo->addItem(QObject::tr("Unreachable"), Verdict::Unreachable);
        combo->addItem(QObject::tr("Unknown"), Verdict::Unknown);
    }

    void addMatches(QComboBox* combo) {
        combo->addItem(QObject::tr("Body contains"), RuleMatch::BodyContains);
        combo->addItem(QObject::tr("Status equals"), RuleMatch::StatusEquals);
        combo->addItem(QObject::tr("Header contains"), RuleMatch::HeaderContains);
    }

    void selectData(QComboBox* combo, const QString& value) {
        const int index = combo->findData(value);
        combo->setCurrentIndex(index >= 0 ? index : 0);
    }
} // namespace

DialogServiceChecks::DialogServiceChecks(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Service checks"));
    resize(860, 600);
    buildUi();
    reloadList();
    reloadWatchdog();
}

void DialogServiceChecks::buildUi() {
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

    restoreButton_ = new QPushButton(tr("Restore built-in rules"), this);
    restoreButton_->setToolTip(tr(
        "Puts this built-in check back to the rules PHANTOM ships, which were verified against the "
        "live service. Your edits to it are discarded; other checks are untouched. A credential you "
        "filled into a header the built-in ships blank - an API key, say - is kept, since restoring "
        "the rules is not meant to log you out of the service."));
    leftColumn->addWidget(restoreButton_);
    root->addLayout(leftColumn, 1);

    auto* rightColumn = new QVBoxLayout();

    auto* checkBox = new QGroupBox(tr("Check"), this);
    auto* form = new QFormLayout(checkBox);
    name_ = new QLineEdit(this);
    form->addRow(tr("Name"), name_);
    url_ = new QLineEdit(this);
    form->addRow(tr("URL"), url_);
    method_ = new QComboBox(this);
    method_->addItems({"GET", "HEAD", "POST"});
    form->addRow(tr("Method"), method_);
    defaultVerdict_ = new QComboBox(this);
    addVerdicts(defaultVerdict_);
    defaultVerdict_->setToolTip(tr(
        "Verdict when the request succeeded but no rule matched. Unknown is the safe default: a "
        "probe that recognised nothing has proved nothing."));
    form->addRow(tr("Default verdict"), defaultVerdict_);
    timeout_ = new QSpinBox(this);
    timeout_->setRange(1000, 60000);
    timeout_->setSingleStep(500);
    timeout_->setSuffix(tr(" ms"));
    form->addRow(tr("Timeout"), timeout_);
    body_ = new QLineEdit(this);
    body_->setPlaceholderText(tr("empty — send no body"));
    body_->setToolTip(tr(
        "Request body, sent as typed. An RPC endpoint given a POST with no body answers about the "
        "malformed request rather than about the thing being checked, so a check aimed at one needs "
        "its payload here."));
    form->addRow(tr("Body"), body_);
    authSapisid_ = new QLineEdit(this);
    authSapisid_->setPlaceholderText(tr("empty — send no Google session"));
    authSapisid_->setToolTip(tr(
        "Value of the SAPISID cookie from a browser signed in to the service. Some Google backends "
        "refuse API keys outright and only decide the region once they know who is asking; this is "
        "the only credential that reaches that decision. Each request is signed with it afresh.\n\n"
        "Paste the whole Cookie header into the headers as well — this field alone is not a "
        "session, it is how possession of one is proved.\n\n"
        "If a service wants a shape this does not produce, add an Authorization header by hand and "
        "it is sent untouched — but one copied from a browser carries a timestamp and stops being "
        "accepted, which is why signing each request is the default.\n\n"
        "Worth knowing before pointing it at a large group: every probe is a signed request from a "
        "different exit address, and a few thousand of those in a few minutes is what account "
        "security machinery is built to notice."));
    form->addRow(tr("Session (SAPISID)"), authSapisid_);
    authOrigin_ = new QLineEdit(this);
    authOrigin_->setPlaceholderText(QStringLiteral("https://aistudio.google.com"));
    authOrigin_->setToolTip(tr(
        "Origin the signature is bound to, and sent alongside it. It has to be the origin the "
        "service expects, because it is part of what gets signed."));
    form->addRow(tr("Session origin"), authOrigin_);
    browserSession_ = new QCheckBox(tr("Take the session from the browser"), this);
    browserSession_->setToolTip(tr(
        "Instead of the Cookie and SAPISID pasted here, read the live Google session out of PHANTOM's "
        "own browser right before each run. Pasted cookies die within about half an hour; the "
        "browser keeps its session fresh.\n\n"
        "The browser is started minimized when needed. If its session is not valid, it opens for a "
        "login and the run waits until you close it (Stop cancels the wait)."));
    form->addRow(QString(), browserSession_);
    rightColumn->addWidget(checkBox);

    // Headers were storable and savable long before they were editable: the
    // field existed on the check and the request carried it, but nothing in the
    // program could put anything in it. A credential a check cannot be given is
    // a check that cannot work.
    auto* headersBox = new QGroupBox(tr("Headers sent with the request"), this);
    auto* headersLayout = new QVBoxLayout(headersBox);
    headers_ = new QTableWidget(this);
    headers_->setColumnCount(2);
    headers_->setHorizontalHeaderLabels({tr("Name"), tr("Value")});
    headers_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    headers_->verticalHeader()->setVisible(false);
    headers_->setMaximumHeight(140);
    headers_->setToolTip(tr(
        "A header with an empty value is not sent - a blank field is one not filled in yet, not a "
        "header wanted empty. Values are stored in the database as typed, so treat a session cookie "
        "here as you would treat it anywhere else on this machine."));
    headersLayout->addWidget(headers_);
    connect(headers_, &QTableWidget::itemChanged, this, [this] { ensureSpareHeader(); });
    rightColumn->addWidget(headersBox);

    auto* rulesBox = new QGroupBox(tr("Rules, first match wins"), this);
    auto* rulesLayout = new QVBoxLayout(rulesBox);
    rules_ = new QTableWidget(this);
    rules_->setColumnCount(4);
    rules_->setHorizontalHeaderLabels({tr("Match"), tr("Value"), tr("Header"), tr("Verdict")});
    rules_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    rules_->verticalHeader()->setVisible(false);
    rulesLayout->addWidget(rules_);

    coverage_ = new QLabel(this);
    coverage_->setWordWrap(true);
    rulesLayout->addWidget(coverage_);
    // Recomputed as the table is edited, so the warning appears while the rule
    // is being written rather than after a run has already sorted servers by it.
    connect(rules_, &QTableWidget::itemChanged, this, [this] {
        ensureSpareRule();
        refreshCoverage();
    });

    rightColumn->addWidget(rulesBox, 1);

    auto* testRow = new QHBoxLayout();
    auto* testButton = new QPushButton(tr("Test now (direct)"), this);
    testButton_ = testButton;
    testButton->setToolTip(tr(
        "Runs the check from this machine, not through a proxy, so you can see whether the rules "
        "classify a real response correctly."));
    testResult_ = new QLabel(this);
    testResult_->setWordWrap(true);
    testRow->addWidget(testButton);
    testRow->addWidget(testResult_, 1);
    rightColumn->addLayout(testRow);

    // The watchdog. Placed here because the thing it needs is a check, and this
    // is where checks are made: pointing it at one from anywhere else would mean
    // a second list of the same items somewhere they are not edited.
    auto* watchBox = new QGroupBox(tr("Watch the server in use"), this);
    auto* watchForm = new QFormLayout(watchBox);
    watchdogCheck_ = new QComboBox(watchBox);
    watchdogCheck_->setToolTip(tr(
        "While an auto selector is running, check the member currently carrying traffic with this "
        "check. A member the check refuses is moved out of the group of servers that passed the "
        "plan, and the selector is pointed at the next one. Only a refusal counts - a server that "
        "simply stopped answering is the selector's own business, and it reacts faster."));
    watchForm->addRow(tr("Check"), watchdogCheck_);
    watchdogInterval_ = new QSpinBox(watchBox);
    watchdogInterval_->setRange(15, 3600);
    watchdogInterval_->setSuffix(tr(" s"));
    watchdogInterval_->setToolTip(tr(
        "How often that check runs. Every run is a real request over the tunnel, so this is "
        "deliberately slower than the selector's own probing."));
    watchForm->addRow(tr("Every"), watchdogInterval_);
    rightColumn->addWidget(watchBox);

    // Global: one browser serves every check that takes its session from it.
    auto* browserBox = new QGroupBox(tr("PHANTOM browser (Google session)"), this);
    auto* browserForm = new QFormLayout(browserBox);
    browserPath_ = new QLineEdit(browserBox);
    browserPath_->setPlaceholderText(BrowserSession::DefaultBrowserPath());
    browserPath_->setToolTip(tr("chrome.exe of a Chromium. Empty: the newest Playwright Chromium."));
    browserForm->addRow(tr("Browser"), browserPath_);
    browserProfile_ = new QLineEdit(browserBox);
    browserProfile_->setPlaceholderText(BrowserSession::DefaultProfileDir());
    browserProfile_->setToolTip(tr("The browser profile that holds the Google login. Empty: the default."));
    browserForm->addRow(tr("Profile"), browserProfile_);
    auto* portRow = new QHBoxLayout();
    browserPort_ = new QSpinBox(browserBox);
    browserPort_->setRange(1024, 65535);
    browserPort_->setToolTip(tr("DevTools port, on 127.0.0.1 only."));
    portRow->addWidget(browserPort_);
    loginTimeout_ = new QSpinBox(browserBox);
    loginTimeout_->setRange(1, 120);
    loginTimeout_->setSuffix(tr(" min"));
    loginTimeout_->setToolTip(tr("How long a run waits for a Google login before it stops."));
    portRow->addWidget(new QLabel(tr("Wait for login"), browserBox));
    portRow->addWidget(loginTimeout_);
    auto* loginButton = new QPushButton(tr("Open browser for login"), browserBox);
    loginButton->setToolTip(tr("Opens the PHANTOM browser at AI Studio. Sign in, then close the browser."));
    portRow->addWidget(loginButton, 1);
    browserForm->addRow(tr("Port"), portRow);
    rightColumn->addWidget(browserBox);
    connect(loginButton, &QPushButton::clicked, this, &DialogServiceChecks::openBrowserForLogin);
    loadBrowserSettings();

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    // Routed through reject() rather than saving here, so that Esc and the
    // window close button - neither of which emits this signal - keep the edits
    // too. Losing a freshly pasted credential to the wrong way of closing a
    // dialog is the kind of thing nobody reports and everybody curses.
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    rightColumn->addWidget(buttons);
    root->addLayout(rightColumn, 2);

    connect(addButton, &QPushButton::clicked, this, &DialogServiceChecks::addCheck);
    connect(cloneButton, &QPushButton::clicked, this, &DialogServiceChecks::cloneCheck);
    connect(removeButton, &QPushButton::clicked, this, &DialogServiceChecks::removeCheck);
    connect(restoreButton_, &QPushButton::clicked, this, &DialogServiceChecks::restoreBuiltin);
    connect(testButton, &QPushButton::clicked, this, &DialogServiceChecks::testNow);
    // The default verdict is the other half of "can this check ever say OK".
    connect(defaultVerdict_, &QComboBox::currentIndexChanged, this, [this] { refreshCoverage(); });
    connect(list_, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem* now, QListWidgetItem* before) {
                if (before != nullptr) commitCurrent();
                if (now == nullptr) return;
                loadInto(dataManager->serviceChecksRepo->GetCheck(now->data(Qt::UserRole).toInt()));
            });
}

void DialogServiceChecks::reloadWatchdog() const {
    if (watchdogCheck_ == nullptr) return;
    const int stored = dataManager->settingsRepo->watchdog_check_id;
    watchdogCheck_->blockSignals(true);
    watchdogCheck_->clear();
    watchdogCheck_->addItem(tr("Off"), -1);
    for (const int checkID : dataManager->serviceChecksRepo->GetAllCheckIds()) {
        const auto check = dataManager->serviceChecksRepo->GetCheck(checkID);
        if (check == nullptr) continue;
        watchdogCheck_->addItem(check->name, checkID);
    }
    // A check the watchdog pointed at can be deleted from this dialog, and the
    // stored id then names nothing. Falling back to "Off" says so, where leaving
    // the box on the first entry would quietly repoint the watchdog at an
    // unrelated check.
    const int index = watchdogCheck_->findData(stored);
    watchdogCheck_->setCurrentIndex(index >= 0 ? index : 0);
    watchdogCheck_->blockSignals(false);

    watchdogInterval_->setValue(dataManager->settingsRepo->watchdog_interval_sec);
}

void DialogServiceChecks::saveWatchdog() const {
    if (watchdogCheck_ == nullptr) return;
    dataManager->settingsRepo->watchdog_check_id =
        watchdogCheck_->currentData().isValid() ? watchdogCheck_->currentData().toInt() : -1;
    dataManager->settingsRepo->watchdog_interval_sec = watchdogInterval_->value();
    dataManager->settingsRepo->Save();
}

void DialogServiceChecks::reloadList(int selectId) {
    list_->blockSignals(true);
    list_->clear();
    for (const int checkID : dataManager->serviceChecksRepo->GetAllCheckIds()) {
        const auto check = dataManager->serviceChecksRepo->GetCheck(checkID);
        if (check == nullptr) continue;
        auto* item = new QListWidgetItem(
            check->builtin ? tr("%1 (built-in)").arg(check->name) : check->name, list_);
        item->setData(Qt::UserRole, checkID);
    }
    list_->blockSignals(false);
    // The watchdog's combo is a second view of this same list, so it is rebuilt
    // whenever the list is - otherwise a check added or deleted here would not
    // become selectable until the dialog was reopened.
    reloadWatchdog();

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

void DialogServiceChecks::buildRuleRow(int row, const CheckRule& rule) {
    auto* match = new QComboBox();
    addMatches(match);
    selectData(match, rule.match);
    rules_->setCellWidget(row, 0, match);

    rules_->setItem(row, 1, new QTableWidgetItem(rule.value));
    rules_->setItem(row, 2, new QTableWidgetItem(rule.header));

    auto* verdict = new QComboBox();
    addVerdicts(verdict);
    selectData(verdict, rule.verdict);
    rules_->setCellWidget(row, 3, verdict);
    // Changing a verdict can be what removes the last way to say OK, so the
    // warning has to follow the combo boxes and not only the typed cells.
    connect(verdict, &QComboBox::currentIndexChanged, this, [this] { refreshCoverage(); });
}

void DialogServiceChecks::fillRules(const std::shared_ptr<ServiceCheck>& check) {
    rules_->setRowCount(static_cast<int>(check->rules.size()) + kSpareRows);
    int row = 0;
    for (const auto& rule : check->rules) buildRuleRow(row++, rule);
    buildRuleRow(row, CheckRule{});
    refreshCoverage();
}

void DialogServiceChecks::fillHeaders(const std::shared_ptr<ServiceCheck>& check) const {
    // Populating fires itemChanged per cell, and letting that through would grow
    // a spare row for every row loaded.
    const QSignalBlocker blocker(headers_);
    headers_->setRowCount(static_cast<int>(check->headers.size()) + kSpareRows);
    int row = 0;
    for (const auto& [name, value] : check->headers) {
        headers_->setItem(row, 0, new QTableWidgetItem(name));
        headers_->setItem(row, 1, new QTableWidgetItem(value));
        ++row;
    }
    for (; row < headers_->rowCount(); ++row) {
        headers_->setItem(row, 0, new QTableWidgetItem(QString()));
        headers_->setItem(row, 1, new QTableWidgetItem(QString()));
    }
}

void DialogServiceChecks::readHeaders(const std::shared_ptr<ServiceCheck>& check) const {
    QList<HeaderPair> headers;
    for (int row = 0; row < headers_->rowCount(); ++row) {
        const auto* nameItem = headers_->item(row, 0);
        const auto* valueItem = headers_->item(row, 1);
        const QString name = nameItem == nullptr ? QString() : nameItem->text().trimmed();
        // A nameless row is the spare one, or one somebody blanked out. An empty
        // value is kept: that is how a built-in advertises the credential it
        // wants without shipping one.
        if (name.isEmpty()) continue;
        headers.append({name, valueItem == nullptr ? QString() : valueItem->text().trimmed()});
    }
    check->headers = headers;
}

void DialogServiceChecks::ensureSpareHeader() {
    const int last = headers_->rowCount() - 1;
    if (last < 0) return;
    const auto* item = headers_->item(last, 0);
    if (item == nullptr || item->text().trimmed().isEmpty()) return;

    const QSignalBlocker blocker(headers_);
    headers_->setRowCount(last + 2);
    headers_->setItem(last + 1, 0, new QTableWidgetItem(QString()));
    headers_->setItem(last + 1, 1, new QTableWidgetItem(QString()));
}

void DialogServiceChecks::ensureSpareRule() {
    const int last = rules_->rowCount() - 1;
    if (last < 0) return;
    const auto* item = rules_->item(last, 1);
    if (item == nullptr || item->text().trimmed().isEmpty()) return;

    // The spare row has just been written into, so there is nowhere left to put
    // the next rule. Without this the table only accepted one new rule per
    // visit, and the second had to wait for the dialog to be reopened.
    rules_->setRowCount(last + 2);
    buildRuleRow(last + 1, CheckRule{});
}

void DialogServiceChecks::refreshCoverage() {
    if (coverage_ == nullptr) return;

    // Read the table rather than the saved check: the point is to warn while the
    // rule is being written, before anything is committed.
    bool anyRule = false;
    bool canSayOk = defaultVerdict_->currentData().toString() == Verdict::Ok;
    for (int row = 0; row < rules_->rowCount(); ++row) {
        const auto* item = rules_->item(row, 1);
        if (item == nullptr || item->text().trimmed().isEmpty()) continue; // spare or blanked row
        anyRule = true;
        const auto* verdict = qobject_cast<QComboBox*>(rules_->cellWidget(row, 3));
        if (verdict != nullptr && verdict->currentData().toString() == Verdict::Ok) canSayOk = true;
    }

    if (!anyRule) {
        coverage_->setText(tr("No rules yet — every answer will be judged \"%1\".")
                               .arg(defaultVerdict_->currentText()));
        coverage_->setStyleSheet(QString());
        return;
    }
    if (!canSayOk) {
        // The exact state the built-in AI Studio check was found in: three rules
        // for the blocked wordings and none for the allowed one, so a perfectly
        // reachable server came back "unknown" and nothing was ever approved.
        coverage_->setText(tr(
            "No rule returns OK and the default verdict is not OK, so this check can never approve "
            "a server — every answer it does not recognise becomes \"%1\". Add the rule that "
            "matches a *working* response, not only the failing ones.")
                               .arg(defaultVerdict_->currentText()));
        coverage_->setStyleSheet("color: #eab308;");
        return;
    }
    coverage_->clear();
    coverage_->setStyleSheet(QString());
}

void DialogServiceChecks::readRules(const std::shared_ptr<ServiceCheck>& check) const {
    QList<CheckRule> rules;
    for (int row = 0; row < rules_->rowCount(); ++row) {
        const auto* match = qobject_cast<QComboBox*>(rules_->cellWidget(row, 0));
        const auto* verdict = qobject_cast<QComboBox*>(rules_->cellWidget(row, 3));
        if (match == nullptr || verdict == nullptr) continue;

        CheckRule rule;
        rule.match = match->currentData().toString();
        rule.verdict = verdict->currentData().toString();
        const auto* valueItem = rules_->item(row, 1);
        rule.value = valueItem == nullptr ? QString() : valueItem->text().trimmed();
        const auto* headerItem = rules_->item(row, 2);
        rule.header = headerItem == nullptr ? QString() : headerItem->text().trimmed();

        // The spare row, and any row somebody blanked out, decide nothing.
        if (rule.value.isEmpty()) continue;
        rules.append(rule);
    }
    check->rules = rules;
}

void DialogServiceChecks::loadInto(const std::shared_ptr<ServiceCheck>& check) {
    current_ = check;
    if (check == nullptr) return;

    name_->setText(check->name);
    url_->setText(check->url);
    method_->setCurrentText(check->method.isEmpty() ? QStringLiteral("GET") : check->method);
    selectData(defaultVerdict_, check->default_verdict);
    timeout_->setValue(check->timeout_ms);
    authSapisid_->setText(check->auth_sapisid);
    authOrigin_->setText(check->auth_origin);
    body_->setText(check->body);
    browserSession_->setChecked(check->browser_session);
    fillHeaders(check);
    fillRules(check);
    testResult_->clear();
    // Only a built-in has anything to be put back to.
    restoreButton_->setEnabled(check->builtin);
    name_->setEnabled(!check->builtin);
}

void DialogServiceChecks::restoreBuiltin() {
    if (current_ == nullptr || !current_->builtin) return;

    const int id = current_->id;
    const QString name = current_->name;
    if (QMessageBox::question(
            this, software_name,
            tr("Replace the rules of \"%1\" with the ones PHANTOM ships? Your edits to this check "
               "will be lost.")
                .arg(name)) != QMessageBox::Yes) {
        return;
    }

    // Not committed first, on purpose: committing would write the edits that are
    // about to be discarded, and a failed restore would then leave them saved.
    if (!dataManager->serviceChecksRepo->RestoreBuiltin(id)) {
        MessageBoxWarning(software_name, tr("\"%1\" has no shipped version to restore.").arg(name));
        return;
    }
    current_.reset();
    reloadList(id);
    // reloadList only reloads the form when the selected row changes, and here
    // it usually does not: the restored check is the one already selected.
    loadInto(dataManager->serviceChecksRepo->GetCheck(id));
}

void DialogServiceChecks::reject() {
    commitCurrent();
    saveWatchdog();
    saveBrowserSettings();
    // A "test now" still waiting for a login has nobody left to report to.
    testCancel_->store(true);
    QDialog::reject();
}

void DialogServiceChecks::commitCurrent() {
    if (current_ == nullptr) return;
    // A built-in is found by name, both by "restore" and by the seeding that
    // delivers new ones - renaming one strands it from its shipped version and
    // makes the next launch seed a second copy beside it. The field is disabled
    // for built-ins; this is the matching half, so a stale widget cannot do it
    // either.
    if (!current_->builtin) {
        current_->name = name_->text().trimmed();
        if (current_->name.isEmpty()) current_->name = tr("Unnamed check");
    }
    current_->url = url_->text().trimmed();
    current_->method = method_->currentText();
    current_->default_verdict = defaultVerdict_->currentData().toString();
    current_->timeout_ms = timeout_->value();
    current_->auth_sapisid = authSapisid_->text().trimmed();
    current_->auth_origin = authOrigin_->text().trimmed();
    current_->body = body_->text();
    current_->browser_session = browserSession_->isChecked();
    readHeaders(current_);
    readRules(current_);
    dataManager->serviceChecksRepo->Save(current_);
}

void DialogServiceChecks::addCheck() {
    commitCurrent();
    auto check = ServiceChecksRepo::NewCheck();
    check->name = tr("New check");
    check->default_verdict = Verdict::Unknown;
    if (!dataManager->serviceChecksRepo->AddCheck(check)) return;
    reloadList(check->id);
}

void DialogServiceChecks::cloneCheck() {
    commitCurrent();
    if (current_ == nullptr) return;
    auto copy = ServiceChecksRepo::NewCheck();
    *copy = *current_;
    copy->id = -1;
    // The copy is the user's, so it is editable and deletable where the
    // original built-in is not. That is the whole point of cloning one.
    copy->builtin = false;
    copy->name = tr("%1 (copy)").arg(current_->name);
    if (!dataManager->serviceChecksRepo->AddCheck(copy)) return;
    reloadList(copy->id);
}

void DialogServiceChecks::removeCheck() {
    if (current_ == nullptr) return;
    const int id = current_->id;
    if (!dataManager->serviceChecksRepo->DeleteCheck(id)) {
        MessageBoxWarning(software_name,
                          tr("Built-in checks cannot be deleted. Clone one and edit the copy."));
        return;
    }
    current_.reset();
    reloadList();
}

void DialogServiceChecks::testNow() {
    commitCurrent();
    if (current_ == nullptr || current_->url.isEmpty()) return;

    testResult_->setText(tr("Requesting..."));

    // Held for the duration. A click on Delete, or a different row in the
    // list, replaces current_ while the request is in flight, and everything
    // after this point would then be reading a check that is either gone or not
    // the one being tested.
    const auto probed = current_;
    testButton_->setEnabled(false);

    if (probed->browser_session) {
        // The session comes from PHANTOM's browser, which may have to be started
        // or shown for a login first - minutes, possibly, so not on this thread.
        saveBrowserSettings();
        testResult_->setText(tr("Taking the Google session from the PHANTOM browser..."));
        const auto cancel = testCancel_;
        const ServiceCheck copy = *probed;
        QPointer<DialogServiceChecks> self(this);
        runOnNewThread([self, cancel, copy] {
            const auto resolved = BrowserSession::Resolve(copy, [cancel] { return cancel->load(); });
            runOnUiThread([self, resolved] {
                if (self == nullptr) return;
                if (resolved.cancelled) {
                    self->testButton_->setEnabled(true);
                    return;
                }
                if (!resolved.error.isEmpty()) {
                    self->testButton_->setEnabled(true);
                    self->testResult_->setText(tr("No Google session: %1").arg(resolved.error));
                    return;
                }
                self->probeCheck(resolved.check);
            });
        });
        return;
    }
    probeCheck(probed);
}

void DialogServiceChecks::loadBrowserSettings() const {
    const auto& settings = dataManager->settingsRepo;
    browserPath_->setText(settings->studio_browser_path);
    browserProfile_->setText(settings->studio_browser_profile);
    browserPort_->setValue(settings->studio_browser_port);
    loginTimeout_->setValue(qMax(1, settings->studio_login_timeout_min));
}

void DialogServiceChecks::saveBrowserSettings() const {
    if (browserPath_ == nullptr) return;
    auto& settings = dataManager->settingsRepo;
    settings->studio_browser_path = browserPath_->text().trimmed();
    settings->studio_browser_profile = browserProfile_->text().trimmed();
    settings->studio_browser_port = browserPort_->value();
    settings->studio_login_timeout_min = loginTimeout_->value();
    settings->Save();
}

void DialogServiceChecks::openBrowserForLogin() {
    saveBrowserSettings();
    QPointer<DialogServiceChecks> self(this);
    runOnNewThread([self] {
        const QString error = BrowserSession::OpenForLogin();
        if (error.isEmpty()) return;
        runOnUiThread([self, error] {
            if (self == nullptr) return;
            MessageBoxWarning(software_name, error);
        });
    });
}

void DialogServiceChecks::probeCheck(const std::shared_ptr<ServiceCheck>& probed) {
    // The request itself runs on a worker: HttpSend blocks for as long as the
    // service takes to answer (its transfer timeout is ten seconds), and a
    // preview that freezes the whole dialog for that long is a preview nobody
    // can cancel. The check travels as a copy held by the lambda, so the answer
    // is applied to the check that was probed even if the user has moved on to
    // another row or closed the editor while it was in flight.
    QPointer<DialogServiceChecks> self(this);
    const ServiceCheck copy = *probed;
    runOnNewThread([self, copy] {
        // The check's own headers go along: they are frequently the credential
        // the service answers on, and a preview sent without them tests a
        // different request from the one every real run makes.
        const auto response = NetworkRequestHelper::HttpSend(copy.method, copy.url, copy.body.toUtf8(),
                                                             false, false, nullptr, copy.ResolvedHeaders());
        runOnUiThread([self, copy, response] {
            if (self == nullptr) return;
            self->testButton_->setEnabled(true);
            const auto held = std::make_shared<ServiceCheck>(copy);
            self->showTestResult(held, response);
        });
    });
}

void DialogServiceChecks::showTestResult(const std::shared_ptr<ServiceCheck>& probed,
                                         const Configs_network::HTTPResponse& response) {
    // An HTTP error is an answer, and for a service check it is often the answer
    // that matters - a refusal names its reason in the body of a 4xx. Treating a
    // non-empty `error` as unreachable reported those as failures and made the
    // checks that matter look broken. Only the absence of a status means nothing
    // came back.
    if (response.status == 0) {
        testResult_->setText(
            tr("Unreachable: %1").arg(response.error.isEmpty() ? tr("no reply") : response.error));
        return;
    }

    QList<HeaderPair> headers;
    for (const auto& [key, value] : response.header) {
        headers.append({QString::fromUtf8(key), QString::fromUtf8(value)});
    }

    QString matched;
    const QString verdict =
        probed->Evaluate(response.status, QString::fromUtf8(response.data), headers, &matched);

    const QString text = matched.isEmpty()
                             ? tr("HTTP %1 · verdict: %2 (no rule matched, default applied)")
                                   .arg(response.status)
                                   .arg(verdict)
                             : tr("HTTP %1 · verdict: %2 — matched %3")
                                   .arg(response.status)
                                   .arg(verdict, matched);
    testResult_->setText(text);
}
