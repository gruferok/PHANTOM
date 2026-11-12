#include "include/ui/setting/RouteItem.h"
#include "include/ui/setting/QuickRuleForm.h"
#include "include/ui/utils/ComboBoxSizing.h"
#include "include/ui/utils/OutboundPicker.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/GroupsRepo.h"
#include "include/global/Configs.hpp"
#include "include/configs/sub/RouteUpdater.hpp"

#include <srslist.h>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QSet>
#include <QVBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSizePolicy>
#include <QStackedWidget>
#include <QGridLayout>
#include <QMouseEvent>
#include <QSignalBlocker>
#include <QTabBar>
#include <QTextEdit>

QString get_outbound_name(int id) {
    if (id == -1) return "proxy";
    if (id == -2) return "direct";
    if (id == Configs::warpBypassID) return "warp-bypass";
    if (id == Configs::zapretID) return "zapret";
    if (auto profile = Configs::dataManager->profilesRepo->GetProfile(id)) return profile->name;
    return "INVALID OUTBOUND";
}

RouteItem::RouteItem(QWidget *parent, const std::shared_ptr<Configs::RouteProfile>& routeChain)
    : QDialog(parent), ui(new Ui::RouteItem) {
    ui->setupUi(this);

    chain = std::make_shared<Configs::RouteProfile>(*routeChain);

    if (chain->IsEmpty()) {
        auto routeItem = std::make_shared<Configs::RouteRule>();
        routeItem->name = "dns-hijack";
        routeItem->protocol = "dns";
        routeItem->action = "hijack-dns";
        chain->Rules << routeItem;
    }

    std::map<QString, int> valueMap;
    for (auto &item: chain->Rules) {
        auto baseName = item->name;
        int randPart;
        if (baseName == "") {
            randPart = int(GetRandomUint64() % 1000);
            baseName = "rule_" + Int2String(randPart);
            lastNum = std::max(lastNum, randPart);
        }
        while (true) {
            valueMap[baseName]++;
            if (valueMap[baseName] > 1) {
                valueMap[baseName]--;
                randPart = int(GetRandomUint64() % 1000);
                baseName = "rule_" + Int2String(randPart);
                lastNum = std::max(lastNum, randPart);
                continue;
            }
            item->name = baseName;
            break;
        }
        ui->route_items->addItem(item->name);
    }

    outbounds = {"proxy", "direct", "warp-bypass", "zapret"};
    outboundMap[0] = -1;
    outboundMap[1] = -2;
    outboundMap[2] = Configs::warpBypassID;
    outboundMap[3] = Configs::zapretID;
    auto proxyListRaw = Configs::dataManager->profilesRepo->GetAllProfileIDNameMapped();
    // QHash rather than QMap: a pool contributes six figures of profiles here, and the tree
    // insert is the difference between this loop taking a moment and taking seconds.
    QHash<int, QString> idToName;
    idToName.reserve(proxyListRaw.size());
    for (const auto& [id, name] : proxyListRaw) idToName.insert(id, name);
    auto groupIDs = Configs::dataManager->groupsRepo->GetGroupsTabOrder();
    for (auto groupID : groupIDs) {
        auto group = Configs::dataManager->groupsRepo->GetGroup(groupID);
        if (!group) continue;
        const QString prefix = "[" + group->name + "] ";
        for (int profileID : group->Profiles()) {
            const auto it = idToName.constFind(profileID);
            if (it == idToName.constEnd()) continue;
            outboundMap[outboundMap.size()] = profileID;
            outbounds << prefix + it.value();
        }
    }
    // One (label, id) list, so the outbound attribute and the quick tab offer the same
    // choices in the same order without each rebuilding it from the two parallel containers.
    outboundOptions.reserve(outbounds.size());
    for (qsizetype i = 0; i < outbounds.size(); ++i) {
        if (!outboundMap.contains(static_cast<int>(i))) continue;
        outboundOptions << qMakePair(outbounds[i], outboundMap[static_cast<int>(i)]);
    }

    for (const auto& item : Configs::ruleSetList) {
        geo_items.append(QString::fromUtf8(item.first.data(), item.first.size()));
    }

    ui->route_name->setText(chain->name);
    ui->rule_preview->setReadOnly(true);
    ui->rule_attr_tabs->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    ui->rule_attr_tabs->setTabsClosable(true);
    connect(ui->rule_attr_tabs, &QTabWidget::tabCloseRequested, this, [this](int index) {
        if (currentIndex < 0) return;
        const QString tabText = ui->rule_attr_tabs->tabText(index);
        if (tabText == QStringLiteral("+")) return;
        applyAttributeVisibilityChange(tabText, false);
    });

    connect(ui->rule_attr_tabs, &QTabWidget::currentChanged, this, [this](int index) {
        if (auto rule = selectedRule(); rule && index >= 0 && index < ui->rule_attr_tabs->count())
            rule->uiActiveAttributeTabLabel = ui->rule_attr_tabs->tabText(index);
        if (QWidget* w = ui->rule_attr_tabs->currentWidget()) {
            w->updateGeometry();
            w->adjustSize();
        }
        ui->rule_attr_tabs->updateGeometry();
    });

    ensurePlusTabBuiltOnce();

    ui->def_out->setCurrentText(Configs::outboundIDToString(chain->defaultOutboundID));

    QStringList ruleItems = {"domain:", "suffix:", "regex:", "keyword:", "ip:", "processName:", "processPath:", "ruleset:"};
    for (const auto& item : Configs::ruleSetList) {
        ruleItems.append("ruleset:" + QString::fromUtf8(item.first.data(), item.first.size()));
    }
    simpleDirect = new AutoCompleteTextEdit("", ruleItems, this);
    simpleBlock = new AutoCompleteTextEdit("", ruleItems, this);
    simpleProxy = new AutoCompleteTextEdit("", ruleItems, this);
    simpleWarpBypass = new AutoCompleteTextEdit("", ruleItems, this);

    ui->simple_direct_box->layout()->replaceWidget(ui->simple_direct, simpleDirect);
    ui->simple_block_box->layout()->replaceWidget(ui->simple_block, simpleBlock);
    ui->simple_proxy_box->layout()->replaceWidget(ui->simple_proxy, simpleProxy);
    ui->simple_warpbypass_box->layout()->replaceWidget(ui->simple_warpbypass, simpleWarpBypass);
    ui->simple_direct->hide();
    ui->simple_block->hide();
    ui->simple_proxy->hide();
    ui->simple_warpbypass->hide();

    simpleDirect->setPlainText(chain->GetSimpleRules(Configs::bypass));
    simpleBlock->setPlainText(chain->GetSimpleRules(Configs::block));
    simpleProxy->setPlainText(chain->GetSimpleRules(Configs::proxy));
    simpleWarpBypass->setPlainText(chain->GetSimpleRules(Configs::warpBypass));

    connect(ui->tabWidget->tabBar(), &QTabBar::currentChanged, this, [=, this]() {
        // Compared against the widget, not a literal index: the quick-add tab sits between
        // Basic and Advanced, and a literal here would silently mean the wrong tab.
        if (ui->tabWidget->tabBar()->currentIndex() == ui->tabWidget->indexOf(ui->tab)) {
            QString res;
            res += chain->UpdateSimpleRules(simpleDirect->toPlainText(), Configs::bypass);
            res += chain->UpdateSimpleRules(simpleBlock->toPlainText(), Configs::block);
            res += chain->UpdateSimpleRules(simpleProxy->toPlainText(), Configs::proxy);
            res += chain->UpdateSimpleRules(simpleWarpBypass->toPlainText(), Configs::warpBypass);
            if (!res.isEmpty()) {
                runOnUiThread([=] {
                    MessageBoxWarning(tr("Invalid rules"), tr("Some rules could not be added:\n") + res);
                });
            }
            if (currentIndex >= 0)
                persistCurrentRuleAttrTabLabel();
            currentIndex = -1;
            applyPendingSelection(); // a rule the quick tab just added stays selected here
            updateRouteItemsView();
            updateRuleSection();
        } else {
            if (currentIndex >= 0)
                persistCurrentRuleAttrTabLabel();
            updateRouteItemsView();
            updateRuleSection();
            simpleDirect->setPlainText(chain->GetSimpleRules(Configs::bypass));
            simpleBlock->setPlainText(chain->GetSimpleRules(Configs::block));
            simpleProxy->setPlainText(chain->GetSimpleRules(Configs::proxy));
            simpleWarpBypass->setPlainText(chain->GetSimpleRules(Configs::warpBypass));
        }
    });

    connect(ui->howtouse_button, &QPushButton::clicked, this, [=]() {
        runOnUiThread([=] {
            MessageBoxInfo(tr("Simple rule manual"), Configs::Information::SimpleRuleInfo);
        });
    });

    connect(ui->rule_name, &QLineEdit::textChanged, this, [=, this](const QString& text) {
        auto rule = selectedRule();
        if (!rule) return;
        rule->name = QString(text);
        auto ruleNameCursorPosition = ui->rule_name->cursorPosition();
        updateRouteItemsView();
        ui->rule_name->setCursorPosition(ruleNameCursorPosition);
    });

    connect(ui->route_items, &QListWidget::currentRowChanged, this, [=, this](const int idx) {
        if (idx == -1) {
            if (currentIndex >= 0)
                persistCurrentRuleAttrTabLabel();
            currentIndex = -1;
            updateRuleSection();
            return;
        }
        if (currentIndex >= 0)
            persistCurrentRuleAttrTabLabel();
        currentIndex = idx;
        updateRuleSection();
    });

    connect(ui->rule_action_combo, &QComboBox::currentTextChanged, this, [=, this](const QString& text) {
        auto rule = selectedRule();
        if (!rule) return;
        rule->set_field_value(QStringLiteral("action"), {text});
        updateRulePreview();
    });

    connect(ui->buttonBox, &QDialogButtonBox::accepted, this, [=, this] {
        accept();
    });
    connect(ui->buttonBox, &QDialogButtonBox::rejected, this, [=, this] {
       QDialog::reject();
    });

    deleteShortcut = new QShortcut(QKeySequence(Qt::Key_Delete), this);

    connect(deleteShortcut, &QShortcut::activated, this, [=, this] {
        on_delete_route_item_clicked();
    });

    setupRemoteSection();
    setupQuickTab();

    updateRuleSection();
    adjustSize();
    // Everything in this dialog is sized from subscription data, and a window that asks for
    // more room than the display has cannot be maximised or resized back down. Pin the
    // minimum to what the screen can show; see ComboBoxSizing.h for the whole chain.
    ClampWindowMinimumToScreen(this);
}

void RouteItem::setupQuickTab() {
    // The quick form offers the same outbounds as the `outbound` attribute, plus block — which
    // the attribute expresses as an action rather than an outbound. Labels of the predefined
    // outbounds are deliberately untranslated: they end up in generated rule names.
    QList<QPair<QString, int>> quickOutbounds;
    quickOutbounds << qMakePair(QStringLiteral("direct"), static_cast<int>(Configs::directID));
    quickOutbounds << qMakePair(QStringLiteral("proxy"), static_cast<int>(Configs::proxyID));
    quickOutbounds << qMakePair(QStringLiteral("block"), static_cast<int>(Configs::blockID));
    quickOutbounds << qMakePair(QStringLiteral("warp-bypass"), static_cast<int>(Configs::warpBypassID));
    quickOutbounds << qMakePair(QStringLiteral("zapret"), static_cast<int>(Configs::zapretID));
    // outboundOptions[0..3] are proxy/direct/warp-bypass/zapret, already covered above; the
    // rest are the server profiles, in group order.
    quickOutbounds.reserve(quickOutbounds.size() + outboundOptions.size());
    for (qsizetype i = 4; i < outboundOptions.size(); ++i) quickOutbounds << outboundOptions[i];

    auto* quickForm = new QuickRuleForm(this, chain, quickOutbounds, geo_items);
    connect(quickForm, &QuickRuleForm::ruleAdded, this, [this](int ruleIndex) {
        if (ruleIndex < 0 || ruleIndex >= chain->Rules.size()) return;
        currentIndex = ruleIndex;
        pendingSelection = chain->Rules[ruleIndex];
        updateRouteItemsView();
        updateRuleSection();
    });
    ui->tabWidget->insertTab(1, quickForm, tr("Quick add"));
}

RouteItem::~RouteItem() {
    delete ui;
}

void RouteItem::setupRemoteSection() {
    // The box is defined in RouteItem.ui; hide it for plain structured profiles.
    if (!chain->isRemote) {
        ui->remoteBox->hide();
        return;
    }
    ui->remoteUrlEdit->setText(chain->remoteURL);
    ui->autoUpdateCheck->setChecked(chain->autoUpdate);
    connect(ui->remotePreviewBtn, &QPushButton::clicked, this, [this] { fetchRemote(false); });
    connect(ui->remoteFetchBtn, &QPushButton::clicked, this, [this] { fetchRemote(true); });
}

void RouteItem::fetchRemote(bool applyToChain) {
    const QString url = ui->remoteUrlEdit->text().trimmed();
    if (!url.startsWith("http://", Qt::CaseInsensitive) && !url.startsWith("https://", Qt::CaseInsensitive)) {
        MessageBoxWarning(tr("Invalid URL"), tr("Enter a valid http(s) URL first."));
        return;
    }
    if (applyToChain && !chain->IsEmpty()) {
        if (QMessageBox::question(this, tr("Fetch from remote"),
                                  tr("This will replace the current rules with the ones fetched from the URL. Continue?"))
            != QMessageBox::StandardButton::Yes) {
            return;
        }
    }

    ui->remotePreviewBtn->setEnabled(false);
    ui->remoteFetchBtn->setEnabled(false);
    const QString origFetch = ui->remoteFetchBtn->text();
    const QString origPreview = ui->remotePreviewBtn->text();
    (applyToChain ? ui->remoteFetchBtn : ui->remotePreviewBtn)->setText(tr("Fetching..."));

    // Reflect the current name field so the "fill name if empty" step in UpdateProfile sees
    // what the user has typed (and doesn't overwrite it with the remote name).
    const QString currentName = ui->route_name->text();

    runOnNewThread([=, this] {
        // For a preview we work on a throwaway copy so the editor's rules are untouched.
        auto target = applyToChain ? chain : std::make_shared<Configs::RouteProfile>(*chain);
        target->isRemote = true;
        target->remoteURL = url;
        target->name = currentName;
        QString warnings;
        const QString err = RouteUpdate::UpdateProfile(target, &warnings);
        runOnUiThread([=, this] {
            ui->remotePreviewBtn->setEnabled(true);
            ui->remoteFetchBtn->setEnabled(true);
            ui->remoteFetchBtn->setText(origFetch);
            ui->remotePreviewBtn->setText(origPreview);
            if (!err.isEmpty()) {
                MessageBoxWarning(tr("Could not fetch routing profile"), err);
                return;
            }
            if (applyToChain) {
                reloadRuleViewsFromChain();
                const QString msg = tr("Loaded %1 rule(s) from the remote URL.").arg(target->Rules.size());
                if (warnings.isEmpty()) MessageBoxInfo(tr("Fetched"), msg);
                else MessageBoxInfo(tr("Fetched with warnings"), msg + "\n\n" + warnings);
            } else {
                auto* dlg = new QDialog(this);
                dlg->setAttribute(Qt::WA_DeleteOnClose);
                dlg->setWindowTitle(tr("Remote routing profile preview"));
                auto* lay = new QVBoxLayout(dlg);
                auto* header = new QLabel(tr("%1 — %2 rule(s)").arg(target->name.isEmpty() ? tr("(unnamed)") : target->name)
                                              .arg(target->Rules.size()), dlg);
                lay->addWidget(header);
                if (!warnings.isEmpty()) {
                    auto* warn = new QLabel(warnings, dlg);
                    warn->setStyleSheet(QStringLiteral("color: #c62828;"));
                    warn->setWordWrap(true);
                    lay->addWidget(warn);
                }
                auto* view = new QPlainTextEdit(dlg);
                view->setReadOnly(true);
                view->setPlainText(QJsonObject2QString(target->ToShareObject(), false));
                view->setLineWrapMode(QPlainTextEdit::NoWrap);
                lay->addWidget(view, 1);
                auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, Qt::Horizontal, dlg);
                connect(buttons, &QDialogButtonBox::rejected, dlg, &QDialog::reject);
                connect(buttons, &QDialogButtonBox::accepted, dlg, &QDialog::accept);
                lay->addWidget(buttons);
                dlg->resize(560, 460);
                dlg->show();
            }
        });
    });
}

void RouteItem::reloadRuleViewsFromChain() {
    currentIndex = -1;
    // A Fetch may have adopted the remote profile name (when the field was empty).
    ui->route_name->setText(chain->name);
    updateRouteItemsView();
    updateRuleSection();
    simpleDirect->setPlainText(chain->GetSimpleRules(Configs::bypass));
    simpleBlock->setPlainText(chain->GetSimpleRules(Configs::block));
    simpleProxy->setPlainText(chain->GetSimpleRules(Configs::proxy));
    simpleWarpBypass->setPlainText(chain->GetSimpleRules(Configs::warpBypass));
    ui->def_out->setCurrentText(Configs::outboundIDToString(chain->defaultOutboundID));
}

void RouteItem::accept() {
    chain->name = ui->route_name->text();

    if (chain->name == "") {
        MessageBoxWarning(tr("Invalid operation"), tr("Cannot create Route Profile with empty name"));
        return;
    }

    if (chain->isRemote) {
        const QString url = ui->remoteUrlEdit->text().trimmed();
        if (url.isEmpty()) {
            MessageBoxWarning(tr("Invalid operation"), tr("Remote routing profiles need a URL."));
            return;
        }
        chain->remoteURL = url;
        chain->autoUpdate = ui->autoUpdateCheck->isChecked();
    }

    // Checked before the simple-rule parsing below, and that ordering is the
    // whole point. UpdateSimpleRules ends in FilterEmptyRules, which now counts
    // a catch-all as empty and removes it - so run afterwards, this guard found
    // nothing left to warn about and the rule vanished without a word. That is
    // precisely the silent loss it exists to prevent.
    if (const auto catchAll = chain->CatchAllRuleNames(); !catchAll.isEmpty()) {
        MessageBoxWarning(tr("Rule matches everything"),
                          tr("These rules choose an outbound but match nothing in particular, so each "
                             "one would take every connection and leave the rules below it, and the "
                             "default outbound, unused:\n\n%1\n\nGive each a condition (domain, "
                             "rule-set, IP...) or delete it.")
                              .arg(catchAll.join("\n")));
        return;
    }

    QString res;
    res += chain->UpdateSimpleRules(simpleDirect->toPlainText(), Configs::bypass);
    res += chain->UpdateSimpleRules(simpleBlock->toPlainText(), Configs::block);
    res += chain->UpdateSimpleRules(simpleProxy->toPlainText(), Configs::proxy);
    res += chain->UpdateSimpleRules(simpleWarpBypass->toPlainText(), Configs::warpBypass);
    if (!res.isEmpty()) {
        runOnUiThread([=] {
            MessageBoxWarning(tr("Invalid rules"), tr("Some rules could not be added, fix them before saving:\n") + res);
        });
        return;
    }

    chain->FilterEmptyRules();

    // A remote profile may legitimately be saved before its first fetch (rules are pulled
    // later via Fetch / Update); only plain profiles must be non-empty.
    if (!chain->isRemote && chain->IsEmpty()) {
        MessageBoxInfo(tr("Empty Route Profile"), tr("No valid rules are in the profile"));
        return;
    }

    chain->defaultOutboundID = Configs::stringToOutboundID(ui->def_out->currentText());

    emit settingsChanged(chain);

    QDialog::accept();
}

void RouteItem::updateRouteItemsView() {
    const QSignalBlocker listBlocker(ui->route_items);
    ui->route_items->clear();
    if (chain->IsEmpty()) return;

    for (const auto& item: chain->Rules) {
        ui->route_items->addItem(item->name);
    }
    if (currentIndex != -1) ui->route_items->setCurrentRow(currentIndex);
}

void RouteItem::syncRuleActionCombo() {
    auto rule = selectedRule();
    if (!rule) return; // checked before blocking signals: an early return must not leave them off
    ui->rule_action_combo->blockSignals(true);
    ui->rule_action_combo->clear();
    ui->rule_action_combo->addItems(Configs::RouteRule::get_values_for_field(QStringLiteral("action")));
    ui->rule_action_combo->setCurrentText(rule->action);
    AdjustComboPopupWidth(ui->rule_action_combo);
    if (rule->canEditAttr("action")) {
        ui->rule_action_combo->setEnabled(true);
    } else {
        ui->rule_action_combo->setEnabled(false);
    }
    ui->rule_action_combo->blockSignals(false);
}

QWidget* RouteItem::makeAttributeEditorPage(const QString& attr) {
    auto* container = new QWidget;
    auto* lay = new QVBoxLayout(container);
    lay->setContentsMargins(8, 8, 8, 8);
    const auto rule = selectedRule();
    const bool editable = rule && rule->canEditAttr(attr);

    const auto addDisabled = [editable](QWidget* w) { w->setEnabled(editable); };

    switch (Configs::RouteRule::get_input_type(attr)) {
        case Configs::trufalse: {
            auto* cb = new QComboBox(container);
            cb->addItems({QStringLiteral("false"), QStringLiteral("true")});
            cb->setCurrentText(rule ? rule->get_current_value_bool(attr) : QString());
            connect(cb, &QComboBox::currentTextChanged, this, [this, attr](const QString& t) {
                auto rule = selectedRule();
                if (!rule) return;
                rule->set_field_value(attr, {t});
                updateRulePreview();
            });
            addDisabled(cb);
            lay->addWidget(cb);
            break;
        }
        case Configs::select: {
            if (attr == QStringLiteral("outbound")) {
                // Not a QComboBox: the choices are every profile the app knows, which a pool
                // pushes into six figures. See OutboundPicker.h.
                auto* picker = new OutboundPicker(container, outboundOptions);
                picker->setCurrentID(rule ? rule->outboundID : Configs::directID);
                connect(picker, &OutboundPicker::outboundChanged, this, [this](int id) {
                    auto rule = selectedRule();
                    if (!rule) return;
                    rule->set_field_value(QStringLiteral("outbound"), {QString::number(id)});
                    updateRulePreview();
                });
                addDisabled(picker);
                lay->addWidget(picker);
                break;
            }
            auto* cb = new QComboBox(container);
            cb->addItems(Configs::RouteRule::get_values_for_field(attr));
            const auto cur = rule ? rule->get_current_value_string(attr) : QStringList();
            cb->setCurrentText(cur.isEmpty() ? QString() : cur[0]);
            connect(cb, &QComboBox::currentTextChanged, this, [this, attr](const QString& t) {
                auto rule = selectedRule();
                if (!rule) return;
                rule->set_field_value(attr, {t});
                updateRulePreview();
            });
            addDisabled(cb);
            AdjustComboPopupWidth(cb);
            lay->addWidget(cb);
            break;
        }
        case Configs::text: {
            if (attr == QStringLiteral("rule_set")) {
                auto* ed = new AutoCompleteTextEdit("", geo_items, container);
                ed->setPlainText(rule ? rule->get_current_value_string(attr).join('\n') : QString());
                ed->setMinimumHeight(100);
                ed->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
                connect(ed, &QPlainTextEdit::textChanged, this, [this, attr, ed] {
                    auto rule = selectedRule();
                    if (!rule) return;
                    // Values pasted as one comma-separated line are split here rather than
                    // stored whole; the preview then shows what the rule actually became.
                    rule->set_field_value(
                        attr, Configs::RouteRule::split_field_values(attr, ed->toPlainText().split('\n')));
                    updateRulePreview();
                });
                addDisabled(ed);
                lay->addWidget(ed, 1);
            } else {
                auto* te = new QPlainTextEdit(container);
                te->setPlainText(rule ? rule->get_current_value_string(attr).join('\n') : QString());
                te->setMinimumHeight(100);
                te->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
                connect(te, &QPlainTextEdit::textChanged, this, [this, attr, te] {
                    auto rule = selectedRule();
                    if (!rule) return;
                    rule->set_field_value(
                        attr, Configs::RouteRule::split_field_values(attr, te->toPlainText().split('\n')));
                    updateRulePreview();
                });
                addDisabled(te);
                lay->addWidget(te, 1);
            }
            break;
        }
    }
    container->setMinimumHeight(100);
    container->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    return container;
}

void RouteItem::ensurePlusTabBuiltOnce() {
    if (ruleAttrPlusList) return;

    auto* container = new QWidget;
    auto* lay = new QVBoxLayout(container);
    lay->setContentsMargins(8, 8, 8, 8);

    auto* hint = new QLabel(tr("Check attributes to show as tabs; unchecking clears their values."), container);
    hint->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    ruleAttrPlusList = new QListWidget(container);
    ruleAttrPlusList->setMinimumHeight(100);
    ruleAttrPlusList->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    ruleAttrPlusList->setObjectName(QStringLiteral("route_rule_attr_plus_list"));
    ruleAttrPlusList->viewport()->installEventFilter(this);
    for (const QString& attr : Configs::RouteRule::tab_attributes()) {
        auto* it = new QListWidgetItem(attr);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Unchecked);
        ruleAttrPlusList->addItem(it);
    }
    lay->addWidget(hint);
    lay->addWidget(ruleAttrPlusList);
    container->setMinimumHeight(100);
    container->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    ui->rule_attr_tabs->addTab(container, QStringLiteral("+"));
    ui->rule_attr_tabs->tabBar()->setTabButton(ui->rule_attr_tabs->count() - 1, QTabBar::RightSide, nullptr);
}

void RouteItem::removeAllAttributeTabsExceptPlus() {
    ensurePlusTabBuiltOnce();
    while (ui->rule_attr_tabs->count() > 1)
        ui->rule_attr_tabs->removeTab(0);
}

void RouteItem::syncPlusListCheckStatesFromRule() {
    if (!ruleAttrPlusList) return;
    const QSignalBlocker b(ruleAttrPlusList);
    if (currentIndex < 0) {
        ruleAttrPlusList->setEnabled(false);
        for (int i = 0; i < ruleAttrPlusList->count(); ++i)
            ruleAttrPlusList->item(i)->setCheckState(Qt::Unchecked);
        return;
    }
    ruleAttrPlusList->setEnabled(true);
    const auto rule = selectedRule();
    if (!rule) return;
    for (int i = 0; i < ruleAttrPlusList->count(); ++i) {
        auto* it = ruleAttrPlusList->item(i);
        it->setCheckState(rule->uiVisibleAttributes.contains(it->text()) ? Qt::Checked : Qt::Unchecked);
        if (!rule->canEditAttr(it->text())) {
            it->setHidden(true);
        } else {
            it->setHidden(false);
        }
    }
}

void RouteItem::persistCurrentRuleAttrTabLabel() {
    auto rule = selectedRule();
    if (!rule) return;
    const int idx = ui->rule_attr_tabs->currentIndex();
    if (idx < 0 || idx >= ui->rule_attr_tabs->count()) return;
    rule->uiActiveAttributeTabLabel = ui->rule_attr_tabs->tabText(idx);
}

void RouteItem::applyStoredRuleAttrTabSelection() {
    int sel = 0;
    if (auto rule = selectedRule()) {
        const QString& pref = rule->uiActiveAttributeTabLabel;
        if (!pref.isEmpty()) {
            for (int i = 0; i < ui->rule_attr_tabs->count(); ++i) {
                if (ui->rule_attr_tabs->tabText(i) == pref) {
                    sel = i;
                    break;
                }
            }
        }
    }
    ui->rule_attr_tabs->setCurrentIndex(sel);
}

void RouteItem::applyAttributeVisibilityChange(const QString& attr, bool visible) {
    auto r = selectedRule();
    if (!r) return;
    persistCurrentRuleAttrTabLabel();
    r->uiAttributeTabsSeeded = true;
    if (visible)
        r->uiVisibleAttributes.insert(attr);
    else {
        r->uiVisibleAttributes.remove(attr);
        r->clear_attribute_value(attr);
    }
    rebuildRuleAttributeTabs();
    updateRulePreview();
}

bool RouteItem::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::MouseButtonRelease) {
        auto* vp = qobject_cast<QWidget*>(watched);
        if (vp && vp->parentWidget()) {
            auto* lw = qobject_cast<QListWidget*>(vp->parentWidget());
            if (lw && lw->objectName() == QLatin1String("route_rule_attr_plus_list")) {
                auto* me = static_cast<QMouseEvent*>(event);
                if (me->button() == Qt::LeftButton) {
                    if (QListWidgetItem* item = lw->itemAt(me->pos())) {
                        lw->setCurrentItem(item);
                        const bool toChecked = (item->checkState() != Qt::Checked);
                        {
                            const QSignalBlocker b(lw);
                            item->setCheckState(toChecked ? Qt::Checked : Qt::Unchecked);
                        }
                        applyAttributeVisibilityChange(item->text(), toChecked);
                        return true;
                    }
                }
            }
        }
    }
    return QDialog::eventFilter(watched, event);
}

void RouteItem::rebuildRuleAttributeTabs() {
    ensurePlusTabBuiltOnce();

    ui->rule_attr_tabs->blockSignals(true);
    removeAllAttributeTabsExceptPlus();

    const auto rule = selectedRule();
    if (!rule) {
        syncPlusListCheckStatesFromRule();
        applyStoredRuleAttrTabSelection();
        ui->rule_attr_tabs->blockSignals(false);
        return;
    }

    for (const QString& attr : Configs::RouteRule::tab_attributes()) {
        if (!rule->uiVisibleAttributes.contains(attr)) continue;
        const int beforePlus = ui->rule_attr_tabs->count() - 1;
        ui->rule_attr_tabs->insertTab(beforePlus, makeAttributeEditorPage(attr), attr);
    }

    syncPlusListCheckStatesFromRule();
    applyStoredRuleAttrTabSelection();

    ui->rule_attr_tabs->blockSignals(false);
}

void RouteItem::updateRuleSection() {
    auto rule = selectedRule();
    if (!rule) {
        {
            const QSignalBlocker nameBlocker(ui->rule_name);
            ui->rule_name->clear();
        }
        ui->rule_preview->clear();
        ui->rule_action_combo->blockSignals(true);
        ui->rule_action_combo->clear();
        ui->rule_action_combo->blockSignals(false);
        rebuildRuleAttributeTabs();
        return;
    }

    rule->ensure_ui_visible_attribute_tabs_seeded();
    {
        const QSignalBlocker nameBlocker(ui->rule_name);
        ui->rule_name->setText(rule->name);
    }
    syncRuleActionCombo();
    rebuildRuleAttributeTabs();
    updateRulePreview();
}

void RouteItem::updateRulePreview() {
    if (currentIndex == -1) return;

    auto rule = selectedRule();
    if (!rule) return;
    ui->rule_preview->setPlainText(QJsonObject2QString(rule->get_rule_json(true), false));
}

void RouteItem::on_new_route_item_clicked() {
    auto routeItem = std::make_shared<Configs::RouteRule>();
    routeItem->name = "rule_" + Int2String(++lastNum);
    chain->Rules << routeItem;
    currentIndex = chain->Rules.size() - 1;

    updateRouteItemsView();
    updateRuleSection();
}

void RouteItem::applyPendingSelection() {
    auto wanted = pendingSelection.lock();
    pendingSelection.reset();
    if (!wanted) return;
    const int idx = static_cast<int>(chain->Rules.indexOf(wanted));
    if (idx >= 0) currentIndex = idx;
}

std::shared_ptr<Configs::RouteRule> RouteItem::selectedRule() const {
    if (currentIndex < 0 || currentIndex >= chain->Rules.size()) return nullptr;
    return chain->Rules[currentIndex];
}

void RouteItem::ensureUniqueRuleName(const std::shared_ptr<Configs::RouteRule>& rule) const {
    QSet<QString> taken;
    for (const auto& r : chain->Rules) {
        if (r != rule) taken.insert(r->name);
    }
    if (rule->name.isEmpty()) rule->name = QStringLiteral("rule");
    if (!taken.contains(rule->name)) return;
    const QString base = rule->name;
    for (int i = 2;; ++i) {
        const QString candidate = QString("%1 (%2)").arg(base).arg(i);
        if (!taken.contains(candidate)) {
            rule->name = candidate;
            return;
        }
    }
}

void RouteItem::appendRules(const QList<std::shared_ptr<Configs::RouteRule>>& rules) {
    if (rules.isEmpty()) return;
    const int firstNew = chain->Rules.size();
    for (const auto& rule : rules) {
        ensureUniqueRuleName(rule);
        chain->Rules << rule;
    }
    currentIndex = firstNew;
    updateRouteItemsView();
    updateRuleSection();
}

void RouteItem::on_import_route_item_clicked() {
    auto* dlg = new QDialog(this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setWindowTitle(tr("Import routing rules"));
    dlg->setWindowModality(Qt::ApplicationModal);

    auto* lay = new QVBoxLayout(dlg);
    auto* hint = new QLabel(tr("Paste a sing-box rule array, a route share link or a base64 blob."), dlg);
    hint->setWordWrap(true);
    lay->addWidget(hint);

    auto* editor = new QPlainTextEdit(dlg);
    editor->setPlaceholderText("[\n  {\"action\": \"route\", \"outbound\": \"direct\", \"domain_suffix\": [\"example.com\"]}\n]");
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    // Pre-fill from the clipboard when it already holds something array-shaped or a route link:
    // that is what a paste would produce anyway, and it saves the round trip.
    const QString clip = QApplication::clipboard()->text().trimmed();
    if (clip.startsWith('[') || clip.startsWith('{') || clip.startsWith("phantom://route/", Qt::CaseInsensitive))
        editor->setPlainText(clip);
    lay->addWidget(editor, 1);

    auto* buttons = new QDialogButtonBox(dlg);
    auto* appendBtn = buttons->addButton(tr("Add to current rules"), QDialogButtonBox::AcceptRole);
    auto* replaceBtn = buttons->addButton(tr("Replace all rules"), QDialogButtonBox::DestructiveRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    lay->addWidget(buttons);

    // Parse first, act second: nothing is touched unless the whole input is understood.
    auto parse = [=, this](QList<std::shared_ptr<Configs::RouteRule>>* out, QString* warnings) -> bool {
        const QString text = editor->toPlainText().trimmed();
        if (text.isEmpty()) {
            MessageBoxWarning(tr("Invalid input"), tr("Nothing to import."));
            return false;
        }
        const auto doc = QJsonDocument::fromJson(text.toUtf8());
        if (doc.isArray()) {
            QString parseError;
            auto rules = Configs::RouteProfile::parseJsonArray(doc.array(), &parseError, warnings);
            if (!parseError.isEmpty()) {
                MessageBoxWarning(tr("Invalid input"), tr("Could not import these rules:\n") + parseError);
                return false;
            }
            *out = rules;
            return true;
        }
        // Not a bare array: fall back to the share formats (link / base64 / share object).
        QString fatal;
        bool wasOldArray = false;
        auto profile = Configs::RouteProfile::FromShareInput(text, &fatal, warnings, &wasOldArray);
        if (!profile) {
            MessageBoxWarning(tr("Invalid input"), tr("Could not import these rules:\n") + fatal);
            return false;
        }
        *out = profile->Rules;
        return true;
    };

    auto report = [=, this](int count, const QString& warnings) {
        const QString msg = tr("Imported %1 rule(s).").arg(count);
        if (warnings.trimmed().isEmpty()) MessageBoxInfo(tr("Imported"), msg);
        else MessageBoxInfo(tr("Imported with warnings"), msg + "\n\n" + warnings);
    };

    connect(appendBtn, &QPushButton::clicked, dlg, [=, this] {
        QList<std::shared_ptr<Configs::RouteRule>> rules;
        QString warnings;
        if (!parse(&rules, &warnings)) return;
        appendRules(rules);
        dlg->accept();
        report(rules.size(), warnings);
    });

    connect(replaceBtn, &QPushButton::clicked, dlg, [=, this] {
        QList<std::shared_ptr<Configs::RouteRule>> rules;
        QString warnings;
        if (!parse(&rules, &warnings)) return;

        // Replacing drops the DNS hijack rule unless the pasted array carries one of its own —
        // the trap that silently turns off DNS interception in NekoBox.
        auto hasHijack = [](const QList<std::shared_ptr<Configs::RouteRule>>& list) {
            for (const auto& r : list) {
                if (r->action == "hijack-dns") return true;
            }
            return false;
        };
        QString question = tr("Replace all %1 rule(s) of this profile with the %2 imported one(s)?")
                               .arg(chain->Rules.size())
                               .arg(rules.size());
        if (hasHijack(chain->Rules) && !hasHijack(rules))
            question += "\n\n" + tr("The current rules include a DNS hijack rule and the imported ones do not: "
                                    "DNS interception will stop working after this.");
        if (QMessageBox::question(dlg, tr("Replace all rules"), question) != QMessageBox::StandardButton::Yes) return;

        chain->Rules.clear();
        currentIndex = -1;
        for (const auto& rule : rules) {
            ensureUniqueRuleName(rule);
            chain->Rules << rule;
        }
        reloadRuleViewsFromChain();
        dlg->accept();
        report(rules.size(), warnings);
    });

    connect(buttons, &QDialogButtonBox::rejected, dlg, &QDialog::reject);

    dlg->resize(560, 420);
    dlg->show();
}

void RouteItem::on_moveup_route_item_clicked() {
    if (currentIndex <= 0 || currentIndex >= chain->Rules.size()) return;
    auto curr = chain->Rules[currentIndex];
    chain->Rules[currentIndex] = chain->Rules[currentIndex - 1];
    chain->Rules[currentIndex - 1] = curr;
    currentIndex--;
    updateRouteItemsView();
}

void RouteItem::on_movedown_route_item_clicked() {
    if (currentIndex < 0 || currentIndex >= chain->Rules.size() - 1) return;
    auto curr = chain->Rules[currentIndex];
    chain->Rules[currentIndex] = chain->Rules[currentIndex + 1];
    chain->Rules[currentIndex + 1] = curr;
    currentIndex++;
    updateRouteItemsView();
}

void RouteItem::on_delete_route_item_clicked() {
    if (currentIndex == -1) return;
    chain->Rules.removeAt(currentIndex);
    if (chain->Rules.empty()) currentIndex = -1;
    else {
        currentIndex--;
        if (currentIndex == -1) currentIndex = 0;
    }
    updateRouteItemsView();
    updateRuleSection();
}
