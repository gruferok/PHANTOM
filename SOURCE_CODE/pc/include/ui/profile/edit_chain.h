#pragma once

#include <QList>
#include <QWidget>

#include "profile_editor.h"
#include "ui_edit_chain.h"

QT_BEGIN_NAMESPACE
namespace Ui {
    class EditChain;
}
QT_END_NAMESPACE

class ProxyItem;

class EditChain : public QWidget, public ProfileEditor {
    Q_OBJECT

public:
    explicit EditChain(QWidget *parent = nullptr);

    ~EditChain() override;

    void onStart(std::shared_ptr<Configs::Profile> _ent) override;

    bool onEnd() override;

private:
    Ui::EditChain *ui;
    std::shared_ptr<Configs::Profile> ent;

    // atRow < 0 appends; anything else inserts at that position, which is what
    // the per-row "+" needs - the position in this list is the hop order.
    void AddProfileToListIfExist(int profileId, int atRow = -1);

    static void ReplaceProfile(ProxyItem *w, int profileId);

    // The hop list as the widget holds it: what the chain would be if the dialog
    // were saved right now.
    [[nodiscard]] QList<int> currentHopIDs() const;

    // Disables the buttons and writes the line under them. A check runs on the
    // core, so the dialog must not be able to start a second one on top.
    void setBusy(bool busy, const QString &status);

    // Auto-pick. The candidates are already ordered by ChainPicker; each attempt
    // probes the chain with that hop in place and moves on to the next one when
    // the chain does not answer.
    void beginAutoPick(int groupID);
    void tryNextAutoPickCandidate();
    void applyAutoPickHop(int profileID);
    void recordChainMarker(int profileID, bool passed, int latencyMs, const QString &error);

    QList<int> pendingCandidates_;
    int autoPickRow_ = -1; // -1: append as the exit hop
    int autoPickTotal_ = 0;
    QString autoPickTarget_; // "row N" or "a new exit hop", for the progress line
    QString lastProbeError_; // why the most recent candidate failed, for the final line
    bool busy_ = false;
    // Set once the dialog is saving: a check still in flight must not rewrite the
    // list behind the profile that has just been stored.
    bool closing_ = false;

private slots:

    void on_select_profile_clicked();

    void on_check_connection_clicked();

    void on_auto_pick_clicked();
};
