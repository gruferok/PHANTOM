#include "include/ui/setting/ZapretTab.h"

#include <algorithm>

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "include/configs/zapret/ZapretManager.h"
#include "include/global/Configs.hpp"
#include "include/global/HTTPRequestHelper.hpp"
#include "include/global/Utils.hpp"

using Configs_zapret::ZapretManager;

ZapretTab::ZapretTab(QWidget* parent) : QWidget(parent) {
    auto& settings = *Configs::dataManager->settingsRepo;
    auto* root = new QVBoxLayout(this);

    // --- state ---------------------------------------------------------------------------
    auto* head = new QHBoxLayout();
    enableCheck = new QCheckBox(tr("Enable zapret"), this);
    enableCheck->setChecked(settings.zapret_enable);
    head->addWidget(enableCheck);
    stateLabel = new QLabel(this);
    head->addWidget(stateLabel, 1);
    root->addLayout(head);

    auto* binRow = new QHBoxLayout();
    binariesLabel = new QLabel(this);
    binRow->addWidget(binariesLabel, 1);
    downloadBtn = new QPushButton(tr("Download"), this);
    binRow->addWidget(downloadBtn);
    root->addLayout(binRow);

    auto* explain = new QLabel(
        tr("Zapret does not send traffic anywhere: it deforms outgoing packets so that a DPI box "
           "cannot reassemble the host name. The connection stays direct. It needs administrator "
           "rights, because it loads the WinDivert driver."), this);
    explain->setWordWrap(true);
    root->addWidget(explain);

    // --- strategy ------------------------------------------------------------------------
    auto* strategyBox = new QGroupBox(tr("Strategy"), this);
    auto* strategyLayout = new QVBoxLayout(strategyBox);
    auto* strategyRow = new QHBoxLayout();
    strategyCombo = new QComboBox(strategyBox);
    for (const auto& preset : ZapretManager::Presets())
        strategyCombo->addItem(QString("%1 — %2").arg(preset.label, preset.note), preset.id);
    for (int i = 0; i < strategyCombo->count(); ++i) {
        if (strategyCombo->itemData(i).toString() == settings.zapret_strategy_id) strategyCombo->setCurrentIndex(i);
    }
    strategyRow->addWidget(strategyCombo, 1);
    strategyLayout->addLayout(strategyRow);

    strategyNote = new QLabel(settings.zapret_strategy_note, strategyBox);
    strategyNote->setWordWrap(true);
    strategyLayout->addWidget(strategyNote);

    auto* probeRow = new QHBoxLayout();
    probeRow->addWidget(new QLabel(tr("Test against"), strategyBox));
    probeHost = new QLineEdit(strategyBox);
    probeHost->setPlaceholderText(tr("a host that is actually blocked, e.g. rutracker.org"));
    probeRow->addWidget(probeHost, 1);
    probeBtn = new QPushButton(tr("Pick automatically"), strategyBox);
    probeRow->addWidget(probeBtn);
    strategyLayout->addLayout(probeRow);

    probeLog = new QPlainTextEdit(strategyBox);
    probeLog->setReadOnly(true);
    probeLog->setMaximumHeight(110);
    probeLog->setVisible(false);
    strategyLayout->addWidget(probeLog);
    root->addWidget(strategyBox);

    // --- lists ---------------------------------------------------------------------------
    auto* listBox = new QGroupBox(tr("Host lists"), this);
    auto* listLayout = new QVBoxLayout(listBox);

    auto* hint = new QLabel(tr("Only hosts on these lists are touched. Rules with the zapret "
                               "outbound are added automatically."), listBox);
    hint->setWordWrap(true);
    listLayout->addWidget(hint);

    userHosts = new QPlainTextEdit(listBox);
    userHosts->setPlaceholderText(tr("One host per line: rutracker.org"));
    userHosts->setMinimumHeight(90);
    listLayout->addWidget(userHosts);

    autoListCheck = new QCheckBox(tr("Self-learning list: let zapret add hosts it sees failing"), listBox);
    autoListCheck->setChecked(settings.zapret_autolist);
    listLayout->addWidget(autoListCheck);

    remoteLists = new QListWidget(listBox);
    remoteLists->setMaximumHeight(90);
    listLayout->addWidget(remoteLists);

    auto* addRow = new QHBoxLayout();
    newListUrl = new QLineEdit(listBox);
    newListUrl->setPlaceholderText(tr("URL of an external host list"));
    addRow->addWidget(newListUrl, 1);
    auto* addBtn = new QPushButton(tr("Add"), listBox);
    auto* removeBtn = new QPushButton(tr("Remove"), listBox);
    auto* updateBtn = new QPushButton(tr("Update"), listBox);
    addRow->addWidget(addBtn);
    addRow->addWidget(removeBtn);
    addRow->addWidget(updateBtn);
    listLayout->addLayout(addRow);
    root->addWidget(listBox, 1);

    // --- ports and exclusions -------------------------------------------------------------
    auto* portBox = new QGroupBox(tr("Filter"), this);
    auto* portLayout = new QFormLayout(portBox);
    portsTcp = new QLineEdit(settings.zapret_ports_tcp, portBox);
    portLayout->addRow(tr("TCP ports"), portsTcp);
    portsUdp = new QLineEdit(settings.zapret_ports_udp, portBox);
    portLayout->addRow(tr("UDP ports"), portsUdp);
    excludedLabel = new QLabel(portBox);
    excludedLabel->setWordWrap(true);
    portLayout->addRow(tr("Never touched"), excludedLabel);
    root->addWidget(portBox);

    // --- wiring ---------------------------------------------------------------------------
    connect(enableCheck, &QCheckBox::toggled, this, [this](bool on) {
        Configs::dataManager->settingsRepo->zapret_enable = on;
        Configs::dataManager->settingsRepo->Save();
        applyAndRestart();
    });
    connect(downloadBtn, &QPushButton::clicked, this, [this] {
        if (busy) return;
        busy = true;
        downloadBtn->setEnabled(false);
        downloadBtn->setText(tr("Downloading..."));
        runOnNewThread([this] {
            const QString error = ZapretManager::Instance()->DownloadBinaries(
                [this](const QString& step) { runOnUiThread([this, step] { downloadBtn->setText(step); }); });
            runOnUiThread([this, error] {
                busy = false;
                downloadBtn->setEnabled(true);
                downloadBtn->setText(tr("Download"));
                if (!error.isEmpty()) MessageBoxWarning(tr("Zapret"), error);
                refreshState();
            });
        });
    });
    connect(strategyCombo, &QComboBox::currentIndexChanged, this, [this] {
        Configs::dataManager->settingsRepo->zapret_strategy_id = strategyCombo->currentData().toString();
        Configs::dataManager->settingsRepo->Save();
        applyAndRestart();
    });
    connect(autoListCheck, &QCheckBox::toggled, this, [this](bool on) {
        Configs::dataManager->settingsRepo->zapret_autolist = on;
        Configs::dataManager->settingsRepo->Save();
        applyAndRestart();
    });
    connect(addBtn, &QPushButton::clicked, this, [this] {
        const QString url = newListUrl->text().trimmed();
        if (!url.startsWith("http://") && !url.startsWith("https://")) {
            MessageBoxWarning(tr("Zapret"), tr("A list source must be an http(s) URL."));
            return;
        }
        auto& lists = Configs::dataManager->settingsRepo->zapret_lists;
        if (!lists.contains(url)) lists << url;
        Configs::dataManager->settingsRepo->Save();
        newListUrl->clear();
        reloadRemoteLists();
        updateRemoteList(url);
    });
    connect(removeBtn, &QPushButton::clicked, this, [this] {
        auto* item = remoteLists->currentItem();
        if (item == nullptr) return;
        const QString url = item->data(Qt::UserRole).toString();
        auto& lists = Configs::dataManager->settingsRepo->zapret_lists;
        lists.removeAll(url);
        Configs::dataManager->settingsRepo->Save();
        QFile::remove(ZapretManager::RemoteListPath(url));
        reloadRemoteLists();
        applyAndRestart();
    });
    connect(updateBtn, &QPushButton::clicked, this, [this] {
        auto* item = remoteLists->currentItem();
        if (item == nullptr) return;
        updateRemoteList(item->data(Qt::UserRole).toString());
    });
    connect(probeBtn, &QPushButton::clicked, this, [this] { startProbe(); });

    loadUserHosts();
    reloadRemoteLists();
    refreshState();

    connect(ZapretManager::Instance(), &ZapretManager::stateChanged, this, [this] { refreshState(); });
}

void ZapretTab::refreshState() {
    auto* manager = ZapretManager::Instance();
    if (manager->IsRunning()) {
        stateLabel->setText(tr("running (winws, pid %1)").arg(manager->ProcessId()));
    } else if (!Configs::IsAdmin()) {
        stateLabel->setText(tr("stopped — needs administrator rights"));
    } else if (Configs::dataManager->settingsRepo->zapret_enable) {
        // Enabled but not running: say what is in the way. A bare "stopped" next to a ticked box
        // is the kind of thing that costs an hour of guessing.
        QString reason;
        (void) manager->BuildArguments(&reason); // built only for the error it reports
        stateLabel->setText(reason.isEmpty() ? tr("stopped") : tr("stopped — %1").arg(reason));
    } else {
        stateLabel->setText(tr("stopped"));
    }

    const auto& commit = Configs::dataManager->settingsRepo->zapret_bin_commit;
    binariesLabel->setText(ZapretManager::BinariesPresent()
                               ? tr("winws is in place (bundle %1)").arg(commit.left(8))
                               : tr("winws is not downloaded yet (about 3 MB)"));
    downloadBtn->setText(ZapretManager::BinariesPresent() ? tr("Re-download") : tr("Download"));

    const QStringList excluded = ZapretManager::ExcludedAddresses();
    excludedLabel->setText(excluded.isEmpty()
                               ? tr("local networks; add a connection and its servers join this list")
                               : tr("local networks, and the servers of the running profile: %1").arg(excluded.join(", ")));
}

void ZapretTab::loadUserHosts() {
    QFile f(ZapretManager::UserListPath());
    if (!f.open(QIODevice::ReadOnly)) return;
    userHosts->setPlainText(QString::fromUtf8(f.readAll()));
}

void ZapretTab::saveUserHosts() {
    QDir().mkpath(ZapretManager::Dir());
    QFile f(ZapretManager::UserListPath());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
    QStringList cleaned;
    for (const auto& line : userHosts->toPlainText().split('\n', Qt::SkipEmptyParts)) {
        const QString host = line.trimmed();
        if (!host.isEmpty()) cleaned << host;
    }
    f.write(cleaned.join('\n').toUtf8());
    if (!cleaned.isEmpty()) f.write("\n");
}

void ZapretTab::reloadRemoteLists() {
    remoteLists->clear();
    for (const auto& url : Configs::dataManager->settingsRepo->zapret_lists) {
        const QString path = ZapretManager::RemoteListPath(url);
        QFileInfo info(path);
        QString state = tr("not downloaded");
        if (info.exists()) {
            // Counted, not estimated from the file size: a number shown to the user has to be one.
            int hosts = 0;
            QFile f(path);
            if (f.open(QIODevice::ReadOnly)) {
                while (!f.atEnd()) {
                    if (!f.readLine().trimmed().isEmpty()) ++hosts;
                }
            }
            state = tr("%1 hosts, updated %2").arg(QString::number(hosts), info.lastModified().toString("dd.MM HH:mm"));
        }
        auto* item = new QListWidgetItem(QString("%1  —  %2").arg(url, state), remoteLists);
        item->setData(Qt::UserRole, url);
    }
}

void ZapretTab::updateRemoteList(const QString& url) {
    if (busy) return;
    busy = true;
    runOnNewThread([this, url] {
        const auto resp = Configs_network::NetworkRequestHelper::HttpGet(url);
        QString error = resp.error;
        if (error.isEmpty()) {
            QDir().mkpath(ZapretManager::Dir());
            QFile f(ZapretManager::RemoteListPath(url));
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(resp.data);
            else error = tr("Could not write the downloaded list.");
        }
        runOnUiThread([this, error] {
            busy = false;
            if (!error.isEmpty()) MessageBoxWarning(tr("Zapret"), error);
            reloadRemoteLists();
            applyAndRestart();
        });
    });
}

void ZapretTab::startProbe() {
    if (busy) return;
    const QString host = probeHost->text().trimmed();
    if (host.isEmpty()) {
        MessageBoxWarning(tr("Zapret"), tr("Name a host to test against — one that is blocked for you."));
        return;
    }
    if (Configs::dataManager->settingsRepo->started_id >= 0) {
        MessageBoxInfo(tr("Zapret"), tr("A profile is running, so this host may travel through the tunnel "
                                        "and every strategy will look like it works. Route it directly, or "
                                        "disconnect first."));
    }

    busy = true;
    probeBtn->setEnabled(false);
    probeLog->setVisible(true);
    probeLog->clear();
    // Only one WinDivert filter at a time, and the process belongs to this thread — so the probe
    // gets a clean field here, not from inside the worker.
    ZapretManager::Instance()->Stop();
    runOnNewThread([this, host] {
        const auto results = ZapretManager::Instance()->ProbeStrategies(
            host, 3, [this](const QString& step) { runOnUiThread([this, step] { probeLog->appendPlainText(step); }); });

        runOnUiThread([this, results, host] {
            busy = false;
            probeBtn->setEnabled(true);
            applyAndRestart(); // put the real filter back, whatever the probe concluded
            // Best result wins; ties go to the earlier preset, which is the simpler one.
            Configs_zapret::ZapretManager::ProbeResult best;
            for (const auto& r : results) {
                if (!r.presetId.isEmpty() && r.successes > best.successes) best = r;
            }
            // A clean baseline comes back as a single result with no preset: the host was never
            // blocked, the probe said so in its own words, and it never tried a strategy. Adding
            // "no strategy got through" underneath that would read as a contradiction.
            if (results.size() == 1 && results.first().presetId.isEmpty()) return;
            if (best.presetId.isEmpty() || best.successes == 0) {
                probeLog->appendPlainText(tr("No strategy got through. Try another host, or check that "
                                             "the traffic to it really goes out directly."));
                return;
            }
            for (int i = 0; i < strategyCombo->count(); ++i) {
                if (strategyCombo->itemData(i).toString() == best.presetId) strategyCombo->setCurrentIndex(i);
            }
            const QString note = tr("picked %1 on %2, %3 of %4 attempts, %5")
                                     .arg(best.label, host)
                                     .arg(best.successes)
                                     .arg(best.attempts)
                                     .arg(QDateTime::currentDateTime().toString("dd.MM HH:mm"));
            strategyNote->setText(note);
            Configs::dataManager->settingsRepo->zapret_strategy_note = note;
            Configs::dataManager->settingsRepo->Save();
        });
    });
}

void ZapretTab::applyAndRestart() {
    saveUserHosts();
    auto& settings = *Configs::dataManager->settingsRepo;
    settings.zapret_ports_tcp = portsTcp->text().trimmed();
    settings.zapret_ports_udp = portsUdp->text().trimmed();
    settings.Save();
    ZapretManager::Instance()->SyncWithSettings();
    refreshState();
}

void ZapretTab::Save() { applyAndRestart(); }
