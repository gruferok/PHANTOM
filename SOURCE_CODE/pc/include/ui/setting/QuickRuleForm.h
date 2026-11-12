#pragma once

#include <QWidget>
#include <QList>
#include <QPair>
#include <QString>

#include <memory>

#include "include/database/entities/RouteProfile.h"

class OutboundPicker;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTableWidget;

// "Quick add" tab of the routing profile editor.
//
// The advanced editor asks the user to know sing-box: which of twenty attributes catches an
// app, that `domain` means the exact name and `domain_suffix` means the sub-domains, that a
// process is matched by name or by path. This form asks instead what is being caught and where
// it should go, and writes the attributes itself.
//
// It never builds a rule that mixes address conditions with process conditions: sing-box joins
// those with AND, so such a rule reads as if it should match and never does.
class QuickRuleForm : public QWidget {
    Q_OBJECT

public:
    // `outboundOptions` are (label, outbound id) pairs — the same list the outbound attribute
    // offers, plus block. `ruleSetNames` are the built-in rule-set names for the picker.
    QuickRuleForm(QWidget* parent,
                  const std::shared_ptr<Configs::RouteProfile>& chain,
                  const QList<QPair<QString, int>>& outboundOptions,
                  const QStringList& ruleSetNames);

signals:
    // A rule was created or extended; the editor must refresh its rule list. Carries the index
    // of the affected rule so the editor can select it.
    void ruleAdded(int ruleIndex);

private:
    // What the user is catching. The value decides both the input widgets and which sing-box
    // attribute the values end up in.
    enum Kind { Domain, Address, Process, Folder, Port, RuleSet };

    // Rule slots the quick form merges into. Conditions from different groups must not share a
    // rule: within a rule sing-box ANDs across groups and ORs inside one.
    enum Group { AddressGroup, ProcessGroup, PortGroup };

    std::shared_ptr<Configs::RouteProfile> chain;
    QList<QPair<QString, int>> outboundOptions;

    QComboBox* kindCombo = nullptr;
    QStackedWidget* pages = nullptr;
    OutboundPicker* outboundPicker = nullptr;
    QCheckBox* separateRuleCheck = nullptr;
    QPlainTextEdit* preview = nullptr;
    QLabel* explanation = nullptr;

    // Domain page
    QComboBox* domainMode = nullptr;
    QPlainTextEdit* domainValues = nullptr;

    // Address page
    QPlainTextEdit* addressValues = nullptr;
    QCheckBox* privateNetworks = nullptr;

    // Process page
    QLineEdit* processFilter = nullptr;
    QTableWidget* processTable = nullptr;
    QComboBox* processMatch = nullptr;
    QLineEdit* processManual = nullptr;

    // Folder page
    QLineEdit* folderPath = nullptr;

    // Port page
    QLineEdit* portValues = nullptr;
    QLineEdit* portRanges = nullptr;

    // Rule-set page
    QComboBox* ruleSetCombo = nullptr;
    QLineEdit* ruleSetUrl = nullptr;

    [[nodiscard]] Kind currentKind() const;
    [[nodiscard]] Group currentGroup() const;
    [[nodiscard]] int currentOutboundID() const;
    [[nodiscard]] QString currentOutboundLabel() const;

    // Values typed by the user, split on newlines and commas. The comma split is deliberate:
    // pasting "a.com, b.com" into a single-line list field is the mistake that produces a rule
    // which looks right and matches nothing.
    [[nodiscard]] static QStringList splitValues(const QString& text);

    // Fill `rule` with the conditions described by the form. Returns an error message when the
    // form is not complete enough to build a rule.
    QString applyConditions(const std::shared_ptr<Configs::RouteRule>& rule) const;

    // The rule a non-separate quick add merges into: same outbound, same condition group.
    [[nodiscard]] QString targetRuleName() const;

    void reloadProcessList();
    void refreshPreview();
    void addRule();

    // Empty the value inputs after a successful add, keeping the kind and the outbound so the
    // next value can be typed straight away.
    void clearValueInputs();
};
