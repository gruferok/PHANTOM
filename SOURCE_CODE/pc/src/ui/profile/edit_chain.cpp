#include "include/ui/profile/edit_chain.h"


#include "include/database/ProfilesRepo.h"
#include "include/global/Utils.hpp"
#include "include/ui/mainwindow_interface.h"
#include "include/ui/profile/ProxyItem.h"

EditChain::EditChain(QWidget *parent) : QWidget(parent), ui(new Ui::EditChain) {
    ui->setupUi(this);
}

EditChain::~EditChain() {
    delete ui;
}

void EditChain::onStart(std::shared_ptr<Configs::Profile> _ent) {
    this->ent = _ent;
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
