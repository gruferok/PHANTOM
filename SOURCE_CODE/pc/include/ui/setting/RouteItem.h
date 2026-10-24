#pragma once

#include <QWidget>
#include <QListWidgetItem>
#include <QDialog>
#include <QEvent>
#include <QShortcut>

#include "3rdparty/qv2ray/v2/ui/QvAutoCompleteTextEdit.hpp"
#include "ui_RouteItem.h"
#include "include/database/entities/RouteProfile.h"

class QListWidget;

class RouteItem : public QDialog {
    Q_OBJECT

public:
    explicit RouteItem(QWidget *parent = nullptr, const std::shared_ptr<Configs::RouteProfile>& routeChain = nullptr);
    ~RouteItem() override;

    std::shared_ptr<Configs::RouteProfile> chain;
signals:
    void settingsChanged(std::shared_ptr<Configs::RouteProfile> routingChain);

private:
    Ui::RouteItem *ui;
    int currentIndex = -1;

    int lastNum = 0;

    QStringList geo_items;

    QShortcut* deleteShortcut;

    QStringList outbounds;

    std::map<int,int> outboundMap;

    // `outbounds` and `outboundMap` zipped: the label offered to the user and the outbound id
    // it stands for. Both pickers that offer outbounds are built from this.
    QList<QPair<QString, int>> outboundOptions;

    AutoCompleteTextEdit* simpleDirect;

    AutoCompleteTextEdit* simpleBlock;

    AutoCompleteTextEdit* simpleProxy;

    AutoCompleteTextEdit* simpleWarpBypass;

    QListWidget* ruleAttrPlusList = nullptr;

    // The "Remote source" box (URL / auto-update / preview / fetch) lives in RouteItem.ui.
    // For plain structured profiles it is hidden; for remote profiles this fills its initial
    // values and wires the Preview/Fetch buttons.
    void setupRemoteSection();

    // Build the "Quick add" tab and insert it between Basic and Advanced.
    void setupQuickTab();

    // Fetch remote content and either preview it (applyToChain=false) or replace the
    // editor's current rules with it (applyToChain=true).
    void fetchRemote(bool applyToChain);

    // Re-sync the rule list + simple-rule editors after chain->Rules is replaced wholesale.
    void reloadRuleViewsFromChain();

    // Give `rule` a name that no other rule in the chain uses, so the rule list (which shows
    // names only) stays unambiguous after an import or a quick add.
    void ensureUniqueRuleName(const std::shared_ptr<Configs::RouteRule>& rule) const;

    // The selected rule, or nullptr when nothing is selected. Editor widgets outlive the rule
    // they were built for (a tab removed from the attribute bar is not destroyed), so a stale
    // widget can still deliver a change signal after the rule list has been replaced by an
    // import. Indexing the list directly in that state reads past its end.
    [[nodiscard]] std::shared_ptr<Configs::RouteRule> selectedRule() const;

    // Append rules to the chain and select the first one. Used by Import JSON and the
    // quick-add tab.
    void appendRules(const QList<std::shared_ptr<Configs::RouteRule>>& rules);

    // A rule to select once the Advanced tab is shown. Switching to that tab re-parses the
    // simple-rule editors and drops the selection, which would otherwise throw away the
    // selection a quick add just made.
    std::weak_ptr<Configs::RouteRule> pendingSelection;

    // Select `pendingSelection` if it is still in the chain, then forget it.
    void applyPendingSelection();

    void ensurePlusTabBuiltOnce();

    void removeAllAttributeTabsExceptPlus();

    void syncPlusListCheckStatesFromRule();

    void persistCurrentRuleAttrTabLabel();

    void applyStoredRuleAttrTabSelection();

    void syncRuleActionCombo();

    void rebuildRuleAttributeTabs();

    [[nodiscard]] QWidget* makeAttributeEditorPage(const QString& attr);

    void updateRuleSection();

    void updateRulePreview();

    void updateRouteItemsView();

    void applyAttributeVisibilityChange(const QString& attr, bool visible);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void accept() override;

    void on_new_route_item_clicked();
    void on_moveup_route_item_clicked();
    void on_movedown_route_item_clicked();
    void on_delete_route_item_clicked();
    void on_import_route_item_clicked();
};
