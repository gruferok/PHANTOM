#include "include/ui/profile/edit_chain.h"


#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/Group.h"
#include "include/database/entities/ProfileTestMarker.h"
#include "include/global/Utils.hpp"
#include "include/testing/ChainPicker.h"
#include "include/ui/mainwindow_interface.h"
#include "include/ui/profile/ProxyItem.h"

#include <QDateTime>
#include <QInputDialog>
#include <QPointer>
#include <QSet>

#include <vector>

namespace {
    // One URL request per attempt, so the ceiling on a run is the number of
    // attempts times the ordinary test timeout. Eight is enough to find a working
    // hop in a measured group without turning one click into a sweep.
    constexpr int kAutoPickAttempts = 8;
} // namespace

EditChain::EditChain(QWidget *parent) : QWidget(parent), ui(new Ui::EditChain) {
    ui->setupUi(this);
    ui->check_status->setVisible(false);
}

EditChain::~EditChain() {
    delete ui;
}

void EditChain::onStart(std::shared_ptr<Configs::Profile> _ent) {
    this->ent = _ent;
    closing_ = false;
    ui->listWidget->clear();
    auto outbound = this->ent->Chain();

    for (auto id: outbound->list) {
        AddProfileToListIfExist(id);
    }
}

bool EditChain::onEnd() {
    if (get_edit_text_name().isEmpty()) {
        MessageBoxWarning(software_name, tr("Name cannot be empty."));
        return false;
    }

    auto outbound = this->ent->Chain();

    QList<int> idList;
    int extracoreCount = 0;
    for (int i = 0; i < ui->listWidget->count(); i++) {
        int id = ui->listWidget->item(i)->data(114514).toInt();
        idList << id;
        auto e = Configs::dataManager->profilesRepo->GetProfile(id);
        if (e != nullptr && e->outbound != nullptr && e->outbound->IsExtraCore()) {
            extracoreCount++;
            // An extra core is a local process listening on 127.0.0.1, so
            // sing-box has to dial it directly rather than through another hop.
            // That is the first hop from this PC, which is the top of the list
            // (index 0) - the build reverses this list, so index 0 becomes the
            // deepest detour, the one dialed from the machine itself.
            if (i != 0) {
                MessageBoxWarning(software_name, tr("A profile that uses an extra core runs on this PC, so it has to be the first hop: move it to the top of the list."));
                return false;
            }
        }
    }
    if (extracoreCount > 1) {
        MessageBoxWarning(software_name, tr("Only one extra-core profile is allowed in a chain."));
        return false;
    }
    outbound->list = idList;

    // Whatever is still being checked belongs to the list as it was before this
    // save; it must not rewrite the rows of the profile now being stored.
    closing_ = true;
    pendingCandidates_.clear();
    return true;
}

// A hop is picked in the main window profile table: the editor hides itself,
// the main window shows a banner saying what is being chosen, and the callback
// brings the editor back - with -1 when the user cancelled.
void EditChain::on_select_profile_clicked() {
    get_edit_dialog()->hide();
    GetMainWindow()->start_select_mode(this, [=,this](int id) {
        ActivateWindow(get_edit_dialog());
        if (id >= 0) AddProfileToListIfExist(id);
    }, tr("Choose a server to add to the chain"));
}

// Whether a profile may be a hop, warning when the reason is worth explaining.
// A chain is a fixed route, while an auto selector moves to another member
// whenever the current one degrades — nesting one would give the chain a hop
// that changes underneath it, so it is refused here instead of failing later at
// build time with a message that points at the wrong thing.
static bool acceptChainHop(const std::shared_ptr<Configs::Profile> &ent) {
    if (ent == nullptr || ent->type == "chain") return false;
    if (ent->type == "autoselector") {
        MessageBoxWarning(software_name, QObject::tr("An auto selector cannot be a hop in a chain: it moves to a different "
                                                     "server on its own whenever one degrades."));
        return false;
    }
    return true;
}

void EditChain::AddProfileToListIfExist(int profileId, int atRow) {
    auto _ent = Configs::dataManager->profilesRepo->GetProfile(profileId);
    if (acceptChainHop(_ent)) {
        auto wI = new QListWidgetItem();
        wI->setData(114514, profileId);
        auto w = new ProxyItem(this, _ent, wI);
        if (atRow < 0 || atRow > ui->listWidget->count()) ui->listWidget->addItem(wI);
        else ui->listWidget->insertItem(atRow, wI);
        ui->listWidget->setItemWidget(wI, w);
        // add button: another hop right below this one, so a chain can be built
        // in place instead of only ever growing at the end
        w->get_add_button()->setToolTip(tr("Add a hop below this one, that is, one step further from this PC"));
        connect(w->get_add_button(), &QPushButton::clicked, w, [=,this] {
            get_edit_dialog()->hide();
            GetMainWindow()->start_select_mode(w, [=,this](int newId) {
                ActivateWindow(get_edit_dialog());
                // Read the row now, not when the button was pressed: rows above
                // this one may have moved while the main window was in front.
                if (newId >= 0) AddProfileToListIfExist(newId, ui->listWidget->row(w->item) + 1);
            }, tr("Choose a server to add to the chain"));
        });
        // change button
        connect(w->get_change_button(), &QPushButton::clicked, w, [=,this] {
            get_edit_dialog()->hide();
            GetMainWindow()->start_select_mode(w, [=,this](int newId) {
                ActivateWindow(get_edit_dialog());
                if (newId >= 0) ReplaceProfile(w, newId);
            }, tr("Choose a server to replace this hop"));
        });
    }
}

void EditChain::ReplaceProfile(ProxyItem *w, int profileId) {
    auto _ent = Configs::dataManager->profilesRepo->GetProfile(profileId);
    if (acceptChainHop(_ent)) {
        w->item->setData(114514, profileId);
        w->ent = _ent;
        w->refresh_data();
    }
}

QList<int> EditChain::currentHopIDs() const {
    QList<int> hopIDs;
    hopIDs.reserve(ui->listWidget->count());
    for (int i = 0; i < ui->listWidget->count(); i++) {
        const auto *item = ui->listWidget->item(i);
        if (item == nullptr) continue;
        hopIDs << item->data(114514).toInt();
    }
    return hopIDs;
}

void EditChain::setBusy(const bool busy, const QString &status) {
    busy_ = busy;
    ui->check_connection->setEnabled(!busy);
    ui->auto_pick->setEnabled(!busy);
    ui->select_profile->setEnabled(!busy);
    ui->check_status->setText(status);
    ui->check_status->setVisible(!status.isEmpty());
}

// Checking the chain the dialog holds, before it is saved. A chain that was just
// assembled is the one case where the ordinary "test this profile" flow cannot
// help: the profile does not exist yet.
void EditChain::on_check_connection_clicked() {
    if (busy_) return;
    const auto hopIDs = currentHopIDs();
    if (hopIDs.isEmpty()) {
        MessageBoxWarning(software_name, tr("Add at least one hop, then the chain can be checked."));
        return;
    }

    setBusy(true, tr("Checking the chain…"));
    QPointer<EditChain> guard(this);
    GetMainWindow()->chain_probe(hopIDs, [guard](const bool ok, const int latencyMs, const QString &error) {
        if (guard == nullptr || guard->closing_) return;
        if (ok) {
            guard->setBusy(false, EditChain::tr("The chain works: it answered in %1 ms.").arg(latencyMs));
        } else {
            guard->setBusy(false, EditChain::tr("The chain did not work: %1").arg(error));
        }
    });
}

void EditChain::on_auto_pick_clicked() {
    if (busy_) return;

    // Where the picked hop goes: the selected row, or the end of the list as the
    // exit server - the same thing "Add hop" would do.
    const int selectedRow = ui->listWidget->currentRow();
    autoPickRow_ = selectedRow >= 0 && selectedRow < ui->listWidget->count() ? selectedRow : -1;

    QStringList names;
    QList<int> groupIDs;
    const auto currentGroup = Configs::dataManager->groupsRepo->CurrentGroup();
    int currentIndex = -1;
    for (const int gid : Configs::dataManager->groupsRepo->GetAllGroupIds()) {
        const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
        // A group with nothing to pick from would only add a dead entry to the
        // list; the user is choosing where hops come from, not browsing.
        if (group == nullptr || group->Profiles().isEmpty()) continue;
        // Two subscriptions may share a name; the dialog returns the text, so the
        // entries have to be distinguishable or the pick would land on the wrong
        // one.
        QString label = group->name;
        if (names.contains(label)) label = QStringLiteral("%1 (%2)").arg(group->name).arg(gid);
        while (names.contains(label)) label += QLatin1Char('*');

        if (currentGroup != nullptr && currentGroup->id == gid) currentIndex = names.size();
        groupIDs << gid;
        names << label;
    }
    if (groupIDs.isEmpty()) {
        MessageBoxWarning(software_name, tr("There are no servers to pick a hop from yet."));
        return;
    }

    bool ok = false;
    const auto chosen = QInputDialog::getItem(this, tr("Auto-pick a hop"),
                                             tr("Take a hop from which group?"), names,
                                             currentIndex >= 0 ? currentIndex : 0, false, &ok);
    if (!ok) return;
    const int index = names.indexOf(chosen);
    if (index < 0 || index >= groupIDs.size()) return;

    beginAutoPick(groupIDs[index]);
}

void EditChain::beginAutoPick(const int groupID) {
    const auto group = Configs::dataManager->groupsRepo->GetGroup(groupID);
    if (group == nullptr) return;

    const auto hopIDs = currentHopIDs();

    // The server a row already holds is not a repeat: replacing a hop with the
    // same server is simply a no-op, and it must not block the search.
    const int replacedID = autoPickRow_ >= 0 && autoPickRow_ < hopIDs.size() ? hopIDs[autoPickRow_] : -1;
    QSet<QString> usedIdentities;
    for (int i = 0; i < hopIDs.size(); i++) {
        if (i == autoPickRow_) continue;
        usedIdentities.insert(Configs::ProfileFilter::IdentityKey(
            Configs::dataManager->profilesRepo->GetProfile(hopIDs[i])));
    }

    std::vector<ChainPicker::Candidate> candidates;
    for (const int profileID : group->Profiles()) {
        if (profileID == replacedID) continue;
        if (autoPickRow_ < 0 && hopIDs.contains(profileID)) continue;
        const auto profile = Configs::dataManager->profilesRepo->GetProfile(profileID);
        if (profile == nullptr || profile->outbound == nullptr) continue;

        const auto identity = Configs::ProfileFilter::IdentityKey(profile).toStdString();

        ChainPicker::Candidate candidate;
        candidate.profileID = profileID;
        candidate.identity = identity;
        candidate.usable = profile->type != QStringLiteral("chain") &&
                           profile->type != QStringLiteral("autoselector");
        candidate.alreadyInChain =
            !identity.empty() && usedIdentities.contains(QString::fromStdString(identity));
        candidate.chainMarkerPassed =
            profile->HasTestMarker(QLatin1String(Configs::TestMarkerIDs::ChainPing)) &&
            profile->TestMarker(QLatin1String(Configs::TestMarkerIDs::ChainPing)).passed;
        candidate.directMarkerPassed =
            profile->HasTestMarker(QLatin1String(Configs::TestMarkerIDs::DirectPing)) &&
            profile->TestMarker(QLatin1String(Configs::TestMarkerIDs::DirectPing)).passed;
        candidate.latencyMs = profile->latency > 0 ? profile->latency : 0;
        candidate.dlBps = profile->dl_bps > 0 ? static_cast<long long>(profile->dl_bps) : 0;
        candidates.push_back(candidate);
    }

    // Already measured rows come first: the group is not tested again just to
    // choose a hop, and a row with no measurement at all is still a candidate -
    // only a later one.
    pendingCandidates_.clear();
    for (const int profileID : ChainPicker::orderCandidates(candidates, kAutoPickAttempts))
        pendingCandidates_ << profileID;
    if (pendingCandidates_.isEmpty()) {
        setBusy(false, tr("Nothing in "%1" can be a hop here: every server in it is already in this "
                          "chain, or is a chain or an auto selector itself.").arg(group->name));
        return;
    }

    autoPickTotal_ = pendingCandidates_.size();
    lastProbeError_.clear();
    // Which row the pick fills is said in every progress line: a selection
    // lingers, and replacing a hop the user did not mean to touch is not
    // something to discover afterwards.
    autoPickTarget_ = autoPickRow_ >= 0
                          ? tr("row %1").arg(autoPickRow_ + 1)
                          : tr("a new exit hop");
    tryNextAutoPickCandidate();
}

void EditChain::tryNextAutoPickCandidate() {
    if (pendingCandidates_.isEmpty()) {
        // The last reason is kept: "nothing worked" alone would hide the case
        // where nothing could even be tried (the core was busy, a hop had been
        // deleted meanwhile).
        setBusy(false, lastProbeError_.isEmpty()
                           ? tr("No hop worked: %1 servers were tried and the chain answered through "
                                "none of them.").arg(autoPickTotal_)
                           : tr("No hop worked: %1 servers were tried, the last one failed with: %2")
                                 .arg(autoPickTotal_)
                                 .arg(lastProbeError_));
        return;
    }

    const int candidateID = pendingCandidates_.takeFirst();
    const int attempt = autoPickTotal_ - pendingCandidates_.size();

    auto hopIDs = currentHopIDs();
    if (autoPickRow_ >= 0 && autoPickRow_ < hopIDs.size()) hopIDs[autoPickRow_] = candidateID;
    else hopIDs << candidateID;

    setBusy(true, tr("Trying hop %1 of %2 for %3…")
                      .arg(attempt)
                      .arg(autoPickTotal_)
                      .arg(autoPickTarget_));
    QPointer<EditChain> guard(this);
    GetMainWindow()->chain_probe(hopIDs, [guard, candidateID](const bool ok, const int latencyMs,
                                                             const QString &error) {
        if (guard == nullptr) return;
        guard->recordChainMarker(candidateID, ok, latencyMs, error);
        if (!ok) guard->lastProbeError_ = error;
        if (guard->closing_) return;
        if (ok) {
            guard->applyAutoPickHop(candidateID);
            guard->setBusy(false, EditChain::tr("The chain works through this hop: %1 ms.").arg(latencyMs));
            guard->pendingCandidates_.clear();
            return;
        }
        guard->tryNextAutoPickCandidate();
    });
}

void EditChain::applyAutoPickHop(const int profileID) {
    if (autoPickRow_ >= 0 && autoPickRow_ < ui->listWidget->count()) {
        if (auto w = qobject_cast<ProxyItem *>(ui->listWidget->itemWidget(ui->listWidget->item(autoPickRow_)))) {
            ReplaceProfile(w, profileID);
            return;
        }
    }
    AddProfileToListIfExist(profileID);
}

// The picked hop's outcome is a marker, not a verdict on the row: this is the
// same "did it carry a chain" question the pipeline's chained retry asks, so it
// is stored under the same stage id and the next auto-pick can start from it
// instead of measuring anything again.
void EditChain::recordChainMarker(const int profileID, const bool passed, const int latencyMs,
                                  const QString &error) {
    const auto profile = Configs::dataManager->profilesRepo->GetProfile(profileID);
    if (profile == nullptr) return;

    Configs::ProfileTestMarker marker;
    marker.stage_id = QLatin1String(Configs::TestMarkerIDs::ChainPing);
    marker.passed = passed;
    marker.measured_at = QDateTime::currentSecsSinceEpoch();
    marker.latency_ms = passed ? latencyMs : -1;
    marker.reason = passed ? QString() : error;
    profile->SetTestMarker(marker);
    Configs::dataManager->profilesRepo->SaveTestMarker(profileID, marker);
}
