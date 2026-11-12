#include "include/ui/setting/QuickRuleForm.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QJsonObject>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include "include/global/GuiUtils.hpp"
#include "include/global/Utils.hpp"
#include "include/sys/ProcessList.hpp"
#include "include/ui/utils/OutboundPicker.h"

namespace {
    // Escape the regex metacharacters of Go's RE2 (what sing-box compiles process_path_regex
    // with). QRegularExpression::escape() is written for PCRE and escapes far more than RE2
    // accepts, so the escaping is done by hand.
    QString escapeForGoRegex(const QString& literal) {
        static const QString meta = QStringLiteral("\\.+*?()[]{}^$|");
        QString res;
        res.reserve(literal.size() * 2);
        for (const QChar c : literal) {
            if (meta.contains(c)) res += '\\';
            res += c;
        }
        return res;
    }

    void applyOutbound(const std::shared_ptr<Configs::RouteRule>& rule, int outboundID) {
        rule->outboundID = outboundID;
        rule->action = outboundID == Configs::blockID ? QStringLiteral("reject") : QStringLiteral("route");
    }

    // Every list-shaped condition the quick form can write. Used to merge a freshly built rule
    // into an existing one.
    const QStringList& mergeableFields() {
        static const QStringList fields = {
            "domain", "domain_suffix", "domain_keyword", "domain_regex",
            "ip_cidr", "rule_set",
            "process_name", "process_path", "process_path_regex",
            "port", "port_range",
        };
        return fields;
    }
} // namespace

QuickRuleForm::QuickRuleForm(QWidget* parent,
                             const std::shared_ptr<Configs::RouteProfile>& chain,
                             const QList<QPair<QString, int>>& outboundOptions,
                             const QStringList& ruleSetNames)
    : QWidget(parent), chain(chain), outboundOptions(outboundOptions) {
    auto* root = new QVBoxLayout(this);

    // --- What are we catching -------------------------------------------------------------
    auto* whatBox = new QGroupBox(tr("What to catch"), this);
    auto* whatLayout = new QVBoxLayout(whatBox);

    kindCombo = new QComboBox(whatBox);
    kindCombo->addItem(tr("Domain"), Domain);
    kindCombo->addItem(tr("IP address / subnet"), Address);
    kindCombo->addItem(tr("Process"), Process);
    kindCombo->addItem(tr("Folder"), Folder);
    kindCombo->addItem(tr("Port"), Port);
    kindCombo->addItem(tr("Built-in list"), RuleSet);
    whatLayout->addWidget(kindCombo);

    pages = new QStackedWidget(whatBox);
    whatLayout->addWidget(pages, 1);

    // Domain page
    {
        auto* page = new QWidget(pages);
        auto* lay = new QFormLayout(page);
        domainMode = new QComboBox(page);
        // Suffix first, and the default: `domain` matches the name and nothing under it, which
        // is the single most common way a hand-written rule ends up never firing.
        domainMode->addItem(tr("Domain and its sub-domains"), QStringLiteral("domain_suffix"));
        domainMode->addItem(tr("Exact domain only"), QStringLiteral("domain"));
        domainMode->addItem(tr("Contains keyword"), QStringLiteral("domain_keyword"));
        domainMode->addItem(tr("Regular expression"), QStringLiteral("domain_regex"));
        lay->addRow(tr("Match"), domainMode);
        domainValues = new QPlainTextEdit(page);
        domainValues->setPlaceholderText(tr("One per line: example.com"));
        lay->addRow(tr("Domains"), domainValues);
        pages->addWidget(page);
    }

    // Address page
    {
        auto* page = new QWidget(pages);
        auto* lay = new QFormLayout(page);
        addressValues = new QPlainTextEdit(page);
        addressValues->setPlaceholderText(tr("One per line: 10.0.0.0/8"));
        lay->addRow(tr("Addresses"), addressValues);
        privateNetworks = new QCheckBox(tr("All private networks (covers IPv6 too)"), page);
        lay->addRow(QString(), privateNetworks);
        pages->addWidget(page);
    }

    // Process page
    {
        auto* page = new QWidget(pages);
        auto* lay = new QVBoxLayout(page);

        auto* topRow = new QHBoxLayout();
        processFilter = new QLineEdit(page);
        processFilter->setPlaceholderText(tr("Filter by name, path or PID"));
        topRow->addWidget(processFilter, 1);
        auto* refreshBtn = new QPushButton(tr("Refresh"), page);
        topRow->addWidget(refreshBtn);
        auto* browseExe = new QPushButton(tr("Browse..."), page);
        topRow->addWidget(browseExe);
        lay->addLayout(topRow);

        processTable = new QTableWidget(0, 3, page);
        processTable->setHorizontalHeaderLabels({tr("PID"), tr("Name"), tr("Path")});
        processTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        processTable->setSelectionMode(QAbstractItemView::SingleSelection);
        processTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        processTable->verticalHeader()->hide();
        processTable->horizontalHeader()->setStretchLastSection(true);
        lay->addWidget(processTable, 1);

        auto* bottom = new QFormLayout();
        processMatch = new QComboBox(page);
        processMatch->addItem(tr("By executable name"), QStringLiteral("process_name"));
        processMatch->addItem(tr("By full path"), QStringLiteral("process_path"));
        bottom->addRow(tr("Match"), processMatch);
        processManual = new QLineEdit(page);
        processManual->setPlaceholderText(tr("Or type it: opera.exe"));
        bottom->addRow(tr("Value"), processManual);
        lay->addLayout(bottom);

        connect(refreshBtn, &QPushButton::clicked, this, [this] { reloadProcessList(); });
        connect(processFilter, &QLineEdit::textChanged, this, [this] { reloadProcessList(); });
        connect(browseExe, &QPushButton::clicked, this, [this, page] {
            const QString file = QFileDialog::getOpenFileName(page, tr("Select an executable"));
            if (file.isEmpty()) return;
            processMatch->setCurrentIndex(1); // a browsed file is a full path
            processManual->setText(QDir::toNativeSeparators(file));
        });
        connect(processTable, &QTableWidget::itemSelectionChanged, this, [this] {
            const int row = processTable->currentRow();
            if (row < 0) return;
            const QString name = processTable->item(row, 1)->text();
            const QString path = processTable->item(row, 2)->text();
            // A process listed without a path (denied by the OS) can still be matched by name,
            // so fall back instead of clearing the field.
            const bool byPath = processMatch->currentIndex() == 1 && !path.isEmpty();
            processManual->setText(byPath ? path : name);
            if (processMatch->currentIndex() == 1 && path.isEmpty()) processMatch->setCurrentIndex(0);
        });
        connect(processMatch, &QComboBox::currentIndexChanged, this, [this] {
            const int row = processTable->currentRow();
            if (row < 0) return;
            const QString path = processTable->item(row, 2)->text();
            if (processMatch->currentIndex() == 1 && !path.isEmpty()) processManual->setText(path);
            if (processMatch->currentIndex() == 0) processManual->setText(processTable->item(row, 1)->text());
        });
        pages->addWidget(page);
    }

    // Folder page
    {
        auto* page = new QWidget(pages);
        auto* lay = new QFormLayout(page);
        auto* row = new QHBoxLayout();
        folderPath = new QLineEdit(page);
        folderPath->setPlaceholderText(tr("C:\\Games"));
        row->addWidget(folderPath, 1);
        auto* browse = new QPushButton(tr("Browse..."), page);
        row->addWidget(browse);
        lay->addRow(tr("Folder"), row);
        connect(browse, &QPushButton::clicked, this, [this, page] {
            const QString dir = QFileDialog::getExistingDirectory(page, tr("Select a folder"));
            if (!dir.isEmpty()) folderPath->setText(QDir::toNativeSeparators(dir));
        });
        pages->addWidget(page);
    }

    // Port page
    {
        auto* page = new QWidget(pages);
        auto* lay = new QFormLayout(page);
        portValues = new QLineEdit(page);
        portValues->setPlaceholderText(QStringLiteral("443, 8080"));
        lay->addRow(tr("Ports"), portValues);
        portRanges = new QLineEdit(page);
        portRanges->setPlaceholderText(QStringLiteral("1000:2000"));
        lay->addRow(tr("Port ranges"), portRanges);
        pages->addWidget(page);
    }

    // Rule-set page
    {
        auto* page = new QWidget(pages);
        auto* lay = new QFormLayout(page);
        ruleSetCombo = new QComboBox(page);
        ruleSetCombo->setEditable(true);
        ruleSetCombo->addItems(ruleSetNames);
        ruleSetCombo->setCurrentText(QString());
        lay->addRow(tr("Built-in list"), ruleSetCombo);
        ruleSetUrl = new QLineEdit(page);
        ruleSetUrl->setPlaceholderText(tr("or a URL to a .srs file"));
        lay->addRow(tr("Custom list"), ruleSetUrl);
        pages->addWidget(page);
    }

    root->addWidget(whatBox, 1);

    // --- Where does it go -----------------------------------------------------------------
    auto* whereBox = new QGroupBox(tr("Where to send it"), this);
    auto* whereLayout = new QFormLayout(whereBox);
    // A picker rather than a combo box: the options are every profile the app knows about,
    // which a pool pushes into six figures. See OutboundPicker.h.
    outboundPicker = new OutboundPicker(whereBox, outboundOptions);
    if (!outboundOptions.isEmpty()) outboundPicker->setCurrentID(outboundOptions.first().second);
    whereLayout->addRow(tr("Outbound"), outboundPicker);
    separateRuleCheck = new QCheckBox(tr("Create a separate rule instead of extending the existing quick rule"), whereBox);
    whereLayout->addRow(QString(), separateRuleCheck);
    root->addWidget(whereBox);

    // --- Result ---------------------------------------------------------------------------
    explanation = new QLabel(this);
    explanation->setWordWrap(true);
    root->addWidget(explanation);

    preview = new QPlainTextEdit(this);
    preview->setReadOnly(true);
    preview->setMaximumHeight(150);
    root->addWidget(preview);

    auto* addBtn = new QPushButton(tr("Add rule"), this);
    root->addWidget(addBtn);

    connect(kindCombo, &QComboBox::currentIndexChanged, this, [this](int index) {
        pages->setCurrentIndex(index);
        if (currentKind() == Process && processTable->rowCount() == 0) reloadProcessList();
        refreshPreview();
    });
    connect(outboundPicker, &OutboundPicker::outboundChanged, this, [this] { refreshPreview(); });
    connect(separateRuleCheck, &QCheckBox::toggled, this, [this] { refreshPreview(); });
    connect(domainMode, &QComboBox::currentIndexChanged, this, [this] { refreshPreview(); });
    connect(domainValues, &QPlainTextEdit::textChanged, this, [this] { refreshPreview(); });
    connect(addressValues, &QPlainTextEdit::textChanged, this, [this] { refreshPreview(); });
    connect(privateNetworks, &QCheckBox::toggled, this, [this] { refreshPreview(); });
    connect(processManual, &QLineEdit::textChanged, this, [this] { refreshPreview(); });
    connect(processMatch, &QComboBox::currentIndexChanged, this, [this] { refreshPreview(); });
    connect(folderPath, &QLineEdit::textChanged, this, [this] { refreshPreview(); });
    connect(portValues, &QLineEdit::textChanged, this, [this] { refreshPreview(); });
    connect(portRanges, &QLineEdit::textChanged, this, [this] { refreshPreview(); });
    connect(ruleSetCombo, &QComboBox::currentTextChanged, this, [this] { refreshPreview(); });
    connect(ruleSetUrl, &QLineEdit::textChanged, this, [this] { refreshPreview(); });
    connect(addBtn, &QPushButton::clicked, this, [this] { addRule(); });

    refreshPreview();
}

QuickRuleForm::Kind QuickRuleForm::currentKind() const {
    return static_cast<Kind>(kindCombo->currentData().toInt());
}

QuickRuleForm::Group QuickRuleForm::currentGroup() const {
    switch (currentKind()) {
        case Process:
        case Folder:
            return ProcessGroup;
        case Port:
            return PortGroup;
        default:
            return AddressGroup;
    }
}

int QuickRuleForm::currentOutboundID() const {
    return outboundPicker->currentID();
}

QString QuickRuleForm::currentOutboundLabel() const {
    return outboundPicker->currentLabel();
}

QStringList QuickRuleForm::splitValues(const QString& text) {
    QStringList res;
    for (const auto& line : text.split('\n', Qt::SkipEmptyParts)) {
        for (const auto& part : line.split(',', Qt::SkipEmptyParts)) {
            const QString trimmed = part.trimmed();
            if (!trimmed.isEmpty() && !res.contains(trimmed)) res << trimmed;
        }
    }
    return res;
}

QString QuickRuleForm::applyConditions(const std::shared_ptr<Configs::RouteRule>& rule) const {
    switch (currentKind()) {
        case Domain: {
            const auto values = splitValues(domainValues->toPlainText());
            if (values.isEmpty()) return tr("Enter at least one domain.");
            rule->set_field_value(domainMode->currentData().toString(), values);
            return {};
        }
        case Address: {
            const auto values = splitValues(addressValues->toPlainText());
            if (values.isEmpty() && !privateNetworks->isChecked())
                return tr("Enter at least one address, or tick the private networks box.");
            if (!values.isEmpty()) rule->set_field_value(QStringLiteral("ip_cidr"), values);
            if (privateNetworks->isChecked()) rule->ip_is_private = true;
            return {};
        }
        case Process: {
            const auto values = splitValues(processManual->text());
            if (values.isEmpty()) return tr("Pick a process from the list or type its name.");
            rule->set_field_value(processMatch->currentData().toString(), values);
            return {};
        }
        case Folder: {
            const QString dir = folderPath->text().trimmed();
            if (dir.isEmpty()) return tr("Pick a folder.");
            // sing-box has no "folder" condition: everything under the folder is expressed as a
            // path regex anchored at the folder. Case-insensitive on Windows, where the
            // filesystem is.
            QString prefix = QDir::toNativeSeparators(dir);
            while (prefix.endsWith(QDir::separator())) prefix.chop(1);
#ifdef Q_OS_WIN
            const QString regex = "(?i)^" + escapeForGoRegex(prefix + QDir::separator()) + ".*";
#else
            const QString regex = "^" + escapeForGoRegex(prefix + QDir::separator()) + ".*";
#endif
            rule->set_field_value(QStringLiteral("process_path_regex"), {regex});
            return {};
        }
        case Port: {
            const auto ports = splitValues(portValues->text());
            const auto ranges = splitValues(portRanges->text());
            if (ports.isEmpty() && ranges.isEmpty()) return tr("Enter a port or a port range.");
            for (const auto& p : ports) {
                bool ok = false;
                const int value = p.toInt(&ok);
                if (!ok || value < 1 || value > 65535) return tr("\"%1\" is not a port number.").arg(p);
            }
            for (const auto& r : ranges) {
                if (!r.contains(':')) return tr("A port range looks like 1000:2000, not \"%1\".").arg(r);
            }
            if (!ports.isEmpty()) rule->set_field_value(QStringLiteral("port"), ports);
            if (!ranges.isEmpty()) rule->set_field_value(QStringLiteral("port_range"), ranges);
            return {};
        }
        case RuleSet: {
            QStringList values = splitValues(ruleSetCombo->currentText());
            const QString url = ruleSetUrl->text().trimmed();
            if (!url.isEmpty()) values << url;
            if (values.isEmpty()) return tr("Pick a built-in list or enter a URL.");
            rule->set_field_value(QStringLiteral("rule_set"), values);
            return {};
        }
    }
    return tr("Unknown rule kind.");
}

QString QuickRuleForm::targetRuleName() const {
    QString group;
    switch (currentGroup()) {
        case AddressGroup: group = QStringLiteral("addresses"); break;
        case ProcessGroup: group = QStringLiteral("processes"); break;
        case PortGroup: group = QStringLiteral("ports"); break;
    }
    // Not translated on purpose: the name is stored data and a rule must not change its
    // identity when the interface language does. ASCII only: this source is compiled without
    // /utf-8, so a non-ASCII literal here reaches the rule name mangled.
    return QString("quick: %1 - %2").arg(currentOutboundLabel(), group);
}

void QuickRuleForm::reloadProcessList() {
    const QString filter = processFilter->text().trimmed();
    const auto processes = Sys::ListRunningProcesses();

    processTable->setUpdatesEnabled(false);
    processTable->setRowCount(0);
    for (const auto& p : processes) {
        if (!filter.isEmpty() &&
            !p.name.contains(filter, Qt::CaseInsensitive) &&
            !p.path.contains(filter, Qt::CaseInsensitive) &&
            !QString::number(p.pid).contains(filter)) continue;

        const int row = processTable->rowCount();
        processTable->insertRow(row);
        processTable->setItem(row, 0, new QTableWidgetItem(QString::number(p.pid)));
        processTable->setItem(row, 1, new QTableWidgetItem(p.name));
        processTable->setItem(row, 2, new QTableWidgetItem(p.path));
    }
    processTable->resizeColumnToContents(0);
    processTable->resizeColumnToContents(1);
    processTable->setUpdatesEnabled(true);
}

void QuickRuleForm::refreshPreview() {
    auto rule = std::make_shared<Configs::RouteRule>();
    applyOutbound(rule, currentOutboundID());
    const QString error = applyConditions(rule);

    QString note;
    if (currentKind() == Folder)
        note = tr("The folder becomes a process path regex, so everything started from it matches.");
    if (currentKind() == Port)
        note = tr("A port condition is ANDed with addresses, so it is kept in its own rule.");

    if (error.isEmpty()) {
        const QString name = separateRuleCheck->isChecked() ? tr("a new rule") : targetRuleName();
        explanation->setText(tr("Goes into: %1. The rule is added at the end of the list; "
                                "reorder it with Move Up / Move Down: sing-box takes the first "
                                "rule that matches.").arg(name) + (note.isEmpty() ? QString() : "\n" + note));
        preview->setPlainText(QJsonObject2QString(rule->get_rule_json(true), false));
    } else {
        explanation->setText(error);
        preview->setPlainText(QString());
    }
}

void QuickRuleForm::addRule() {
    auto built = std::make_shared<Configs::RouteRule>();
    applyOutbound(built, currentOutboundID());
    const QString error = applyConditions(built);
    if (!error.isEmpty()) {
        MessageBoxWarning(tr("Incomplete rule"), error);
        return;
    }

    std::shared_ptr<Configs::RouteRule> target;
    int targetIndex = -1;
    if (!separateRuleCheck->isChecked()) {
        const QString name = targetRuleName();
        for (int i = 0; i < chain->Rules.size(); ++i) {
            // Only merge into a rule this form owns: a rule the user renamed or built by hand
            // keeps its meaning.
            if (chain->Rules[i]->name == name && chain->Rules[i]->type == Configs::custom) {
                target = chain->Rules[i];
                targetIndex = i;
                break;
            }
        }
    }

    if (target == nullptr) {
        built->name = separateRuleCheck->isChecked()
                          ? QString("quick: %1").arg(currentOutboundLabel())
                          : targetRuleName();
        chain->Rules << built;
        targetIndex = chain->Rules.size() - 1;
    } else {
        for (const auto& field : mergeableFields()) {
            const auto incoming = built->get_current_value_string(field);
            if (incoming.isEmpty()) continue;
            QStringList merged = target->get_current_value_string(field);
            for (const auto& v : incoming) {
                if (!merged.contains(v)) merged << v;
            }
            target->set_field_value(field, merged);
        }
        if (built->ip_is_private) target->ip_is_private = true;
        applyOutbound(target, currentOutboundID());
    }

    const QString ruleName = chain->Rules[targetIndex]->name;
    emit ruleAdded(targetIndex);

    clearValueInputs(); // triggers refreshPreview() through the change signals
    explanation->setText(tr("Added to rule \"%1\". It is selected on the Advanced tab.").arg(ruleName));
    preview->setPlainText(QJsonObject2QString(chain->Rules[targetIndex]->get_rule_json(true), false));
}

void QuickRuleForm::clearValueInputs() {
    domainValues->clear();
    addressValues->clear();
    privateNetworks->setChecked(false);
    processManual->clear();
    folderPath->clear();
    portValues->clear();
    portRanges->clear();
    ruleSetCombo->setCurrentText(QString());
    ruleSetUrl->clear();
}
