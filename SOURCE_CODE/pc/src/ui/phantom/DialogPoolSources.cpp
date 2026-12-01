#include "include/ui/phantom/DialogPoolSources.h"

#include "include/configs/pool/RepoScanner.h"
#include "include/database/PoolSourcesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/SubIdentitiesRepo.h"
#include "include/database/entities/PoolSource.h"
#include "include/database/entities/SubIdentity.h"
#include "include/global/Configs.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTime>
#include <QTimeEdit>
#include <QVBoxLayout>

using namespace Configs;

namespace {
    constexpr int kInherit = -1;

    // Which page of the payload stack a kind edits. Written as a switch on the
    // enum rather than as the order the widgets were added, so that reordering
    // the combo box cannot quietly point a kind at the wrong field.
    // Wraps a fixed-height control so it sits at the top of a stacked page
    // instead of being stretched down it.
    QWidget* topAligned(QWidget* inner) {
        auto* page = new QWidget(inner->parentWidget());
        auto* layout = new QVBoxLayout(page);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(inner);
        layout->addStretch(1);
        return page;
    }

    int pageFor(SourceKind kind) {
        switch (kind) {
            case SourceKind::UrlList: return 1;
            case SourceKind::Raw: return 2;
            case SourceKind::Repository: return 3;
            default: return 0;
        }
    }

    QString describeStatus(const PoolSource& source) {
        if (source.last_updated == 0) {
            return source.kind == SourceKind::UrlList
                       ? QObject::tr("Never refreshed. %n address(es) listed.", "", static_cast<int>(source.Urls().size()))
                       : QObject::tr("Never refreshed.");
        }

        QString text = QObject::tr("Refreshed %1 — %2 servers.")
                           .arg(QDateTime::fromSecsSinceEpoch(source.last_updated).toString("yyyy-MM-dd HH:mm"))
                           .arg(source.last_count);
        if (source.kind == SourceKind::UrlList) {
            text += QObject::tr(" %n address(es) listed.", "", static_cast<int>(source.Urls().size()));
        }
        // Shown alongside the count rather than instead of it: a list source can
        // fail on one address and still have brought back most of its servers,
        // and reporting only the failure would read as "nothing came back".
        if (!source.last_error.isEmpty()) {
            text += QObject::tr("\nLast failure: %1").arg(source.last_error);
        }

        // What the source is actually worth. Two numbers rather than one,
        // because they answer different questions: the first is how much of what
        // this source lists survives the plan, and the second is how much of
        // that nothing else carries - which is the one to read before deleting a
        // subscription, since a source can score well on the first and still be
        // free to remove.
        if (source.stats_at != 0 && source.listed_count > 0) {
            const double share = 100.0 * source.alive_count / source.listed_count;
            text += QObject::tr("\nAlive %1 of %2 (%3%), of them only here: %4")
                        .arg(source.alive_count)
                        .arg(source.listed_count)
                        .arg(share, 0, 'f', 1)
                        .arg(source.unique_alive_count);
        } else if (source.stats_at != 0) {
            // Counted, and the answer was nothing. Saying so beats leaving the
            // line out, which reads as "not measured yet".
            text += QObject::tr("\nNo live servers from this source.");
        }
        return text;
    }
} // namespace

DialogPoolSources::DialogPoolSources(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Pool sources"));
    resize(900, 640);
    buildUi();
    reloadList();
}

void DialogPoolSources::buildUi() {
    auto* root = new QHBoxLayout(this);

    auto* leftColumn = new QVBoxLayout();
    list_ = new QListWidget(this);
    leftColumn->addWidget(list_, 1);
    auto* listButtons = new QHBoxLayout();
    auto* addButton = new QPushButton(tr("New"), this);
    auto* removeButton = new QPushButton(tr("Delete"), this);
    listButtons->addWidget(addButton);
    listButtons->addWidget(removeButton);
    leftColumn->addLayout(listButtons);
    root->addLayout(leftColumn, 1);

    auto* rightColumn = new QVBoxLayout();

    auto* sourceBox = new QGroupBox(tr("Source"), this);
    auto* form = new QFormLayout(sourceBox);
    name_ = new QLineEdit(this);
    form->addRow(tr("Name"), name_);

    kind_ = new QComboBox(this);
    kind_->addItem(tr("Subscription"), static_cast<int>(SourceKind::Subscription));
    kind_->addItem(tr("URL list"), static_cast<int>(SourceKind::UrlList));
    kind_->addItem(tr("Repository"), static_cast<int>(SourceKind::Repository));
    kind_->addItem(tr("Pasted links"), static_cast<int>(SourceKind::Raw));
    kind_->setToolTip(tr(
        "Subscription — one address.\n"
        "URL list — several addresses under one name, refreshed together and deduplicated "
        "against each other.\n"
        "Repository — a link to a GitHub project; every refresh asks it which files it holds "
        "now and reads them all. Use this when a project scatters its servers across folders, "
        "so that new files are picked up without editing anything.\n"
        "Pasted links — share links typed in once; nothing is fetched."));
    form->addRow(tr("Kind"), kind_);

    identity_ = new QComboBox(this);
    identity_->setToolTip(tr("Which client this source is fetched as. Pasted links are never fetched, "
                             "so the identity does not apply to them."));
    form->addRow(tr("Client identity"), identity_);

    enabled_ = new QCheckBox(tr("Take part in refreshes"), this);
    enabled_->setToolTip(tr("A disabled source is skipped entirely: it is not fetched, and its servers "
                            "are neither refreshed nor removed. Deleting the source instead lets the next "
                            "refresh take its servers with it."));
    form->addRow(QString(), enabled_);

    // One field is shown at a time because exactly one is meaningful; showing
    // both would invite filling in the one that is ignored.
    payload_ = new QStackedWidget(this);
    url_ = new QLineEdit(this);
    url_->setPlaceholderText("https://...");
    urls_ = new QPlainTextEdit(this);
    urls_->setPlaceholderText(tr("One subscription URL per line. A line starting with # is skipped."));
    links_ = new QPlainTextEdit(this);
    links_->setPlaceholderText(tr("One share link per line: vless://, vmess://, ss://, trojan://…"));

    // A stacked widget is as tall as its tallest page, and two of these pages
    // are text areas. Without the stretch underneath it, the one-line field
    // stretched to that whole height and left the URL floating in the middle of
    // an empty box, which reads as a broken form rather than a roomy one.
    payload_->addWidget(topAligned(url_));
    payload_->addWidget(urls_);
    payload_->addWidget(links_);
    payload_->addWidget(buildRepoPage());
    // The page index has to follow the enum, not the order the widgets were
    // added, or a reordered combo box would silently show the wrong field.
    payload_->setCurrentIndex(0);
    form->addRow(tr("Address"), payload_);

    status_ = new QLabel(this);
    status_->setWordWrap(true);
    status_->setEnabled(false);
    form->addRow(QString(), status_);
    rightColumn->addWidget(sourceBox, 1);

    auto* refreshBox = new QGroupBox(tr("Refresh"), this);
    auto* refreshForm = new QFormLayout(refreshBox);
    quarantineHours_ = new QSpinBox(this);
    quarantineHours_->setRange(0, 24 * 365);
    quarantineHours_->setSuffix(tr(" h"));
    quarantineHours_->setToolTip(tr(
        "How long a rejected server stays out of the pool before a source may list it again. "
        "0 lets every refresh bring the whole quarantine back, which means re-testing it every run."));
    refreshForm->addRow(tr("Quarantine lasts"), quarantineHours_);
    runPlanAfter_ = new QCheckBox(tr("Run the test plan when the refresh finishes"), this);
    refreshForm->addRow(QString(), runPlanAfter_);

    auto* autoRowWidget = new QWidget(this);
    auto* autoRow = new QHBoxLayout(autoRowWidget);
    autoRow->setContentsMargins(0, 0, 0, 0);
    autoUpdateMode_ = new QComboBox(autoRowWidget);
    autoUpdateMode_->addItem(tr("Disabled"), 0);
    autoUpdateMode_->addItem(tr("Every N min"), 1);
    autoUpdateMode_->addItem(tr("Daily at"), 2);
    autoUpdateMinutes_ = new QSpinBox(autoRowWidget);
    autoUpdateMinutes_->setRange(15, 24 * 60 * 30);
    autoUpdateMinutes_->setSuffix(tr(" min"));
    autoUpdateAt_ = new QTimeEdit(autoRowWidget);
    autoUpdateAt_->setDisplayFormat(QStringLiteral("HH:mm"));
    autoRow->addWidget(autoUpdateMode_);
    autoRow->addWidget(autoUpdateMinutes_);
    autoRow->addWidget(autoUpdateAt_);
    autoRow->addStretch(1);
    refreshForm->addRow(tr("Auto update"), autoRowWidget);
    rightColumn->addWidget(refreshBox);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* refreshButton = buttons->addButton(tr("Refresh now"), QDialogButtonBox::ActionRole);
    connect(buttons, &QDialogButtonBox::rejected, this, [this] {
        commitCurrent();
        accept();
    });
    connect(refreshButton, &QPushButton::clicked, this, [this] {
        commitCurrent();
        refreshRequested_ = true;
        accept();
    });
    rightColumn->addWidget(buttons);
    root->addLayout(rightColumn, 2);

    identity_->addItem(tr("Inherit global settings"), kInherit);
    for (const int identityID : dataManager->subIdentitiesRepo->GetAllIdentityIds()) {
        const auto identity = dataManager->subIdentitiesRepo->GetIdentity(identityID);
        if (identity == nullptr) continue;
        identity_->addItem(identity->name, identityID);
    }

    quarantineHours_->setValue(dataManager->settingsRepo->pool_quarantine_hours);
    runPlanAfter_->setChecked(dataManager->settingsRepo->pool_run_plan_after_update);

    const auto syncAutoUpdateUi = [this] {
        const int mode = autoUpdateMode_->currentData().toInt();
        autoUpdateMinutes_->setVisible(mode == 1);
        autoUpdateAt_->setVisible(mode == 2);
    };
    const QTime at = QTime::fromString(dataManager->settingsRepo->pool_auto_update_at, QStringLiteral("HH:mm"));
    if (!dataManager->settingsRepo->pool_auto_update_at.isEmpty() && at.isValid()) {
        autoUpdateMode_->setCurrentIndex(autoUpdateMode_->findData(2));
        autoUpdateAt_->setTime(at);
        autoUpdateMinutes_->setValue(60);
    } else if (dataManager->settingsRepo->pool_auto_update_minutes > 0) {
        autoUpdateMode_->setCurrentIndex(autoUpdateMode_->findData(1));
        autoUpdateMinutes_->setValue(qMax(15, dataManager->settingsRepo->pool_auto_update_minutes));
        autoUpdateAt_->setTime(QTime(3, 0));
    } else {
        autoUpdateMode_->setCurrentIndex(autoUpdateMode_->findData(0));
        autoUpdateMinutes_->setValue(60);
        autoUpdateAt_->setTime(QTime(3, 0));
    }
    syncAutoUpdateUi();
    connect(autoUpdateMode_, &QComboBox::currentIndexChanged, this, syncAutoUpdateUi);

    connect(addButton, &QPushButton::clicked, this, &DialogPoolSources::addSource);
    connect(removeButton, &QPushButton::clicked, this, &DialogPoolSources::removeSource);
    connect(kind_, &QComboBox::currentIndexChanged, this, [this] { applyKindToForm(); });
    connect(list_, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem* now, QListWidgetItem* before) {
                if (before != nullptr) commitCurrent();
                if (now == nullptr) return;
                loadInto(dataManager->poolSourcesRepo->GetSource(now->data(Qt::UserRole).toInt()));
            });
}

QWidget* DialogPoolSources::buildRepoPage() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);

    auto* row = new QHBoxLayout();
    repo_ = new QLineEdit(page);
    repo_->setPlaceholderText(tr("https://github.com/owner/project — or …/tree/main/folder"));
    auto* scanButton = new QPushButton(tr("Scan now"), page);
    scanButton->setToolTip(tr(
        "Asks the project which files it holds and reports how many of them look like they carry "
        "servers. Nothing is imported: this only shows what a refresh would read."));
    row->addWidget(repo_, 1);
    row->addWidget(scanButton);
    layout->addLayout(row);

    repoScan_ = new QLabel(page);
    repoScan_->setWordWrap(true);
    repoScan_->setEnabled(false);
    repoScan_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    layout->addWidget(repoScan_);
    layout->addStretch(1);

    connect(scanButton, &QPushButton::clicked, this, &DialogPoolSources::scanRepository);
    return page;
}

void DialogPoolSources::scanRepository() {
    const QString url = repo_->text().trimmed();
    if (url.isEmpty()) return;
    if (!RepoScanner::Handles(url)) {
        repoScan_->setText(tr("Not a repository link this can scan. Expected a github.com project URL."));
        return;
    }

    repoScan_->setText(tr("Scanning..."));
    // One request, and HttpGet spins its own event loop, so the dialog stays
    // drawn while it runs. Doing it on a thread would buy nothing here and cost
    // a cancellation path nobody would use.
    repoScan_->repaint();

    const auto scan = RepoScanner::Discover(url, nullptr);
    if (!scan.error.isEmpty()) {
        repoScan_->setText(tr("Scan failed: %1").arg(scan.error));
        return;
    }

    QString text = tr("%1 candidate files out of %2 in the project.")
                       .arg(scan.urls.size())
                       .arg(scan.blobs);
    if (!scan.warning.isEmpty()) text += tr("\nNote: %1.").arg(scan.warning);
    // Three names are enough to recognise the shape of what was found without
    // turning the label into the list itself.
    QStringList sample;
    for (const auto& found : scan.urls.mid(0, 3)) sample << found.section('/', 6);
    if (!sample.isEmpty()) text += tr("\nFor example: %1").arg(sample.join(", "));
    repoScan_->setText(text);
}

void DialogPoolSources::applyKindToForm() const {
    const auto kind = static_cast<SourceKind>(kind_->currentData().toInt());
    payload_->setCurrentIndex(pageFor(kind));
    identity_->setEnabled(kind != SourceKind::Raw);
}

QString DialogPoolSources::labelFor(const PoolSource& source) const {
    QString label = source.name.isEmpty() ? tr("Unnamed source") : source.name;
    // The whole point of a list source is that one row stands for many
    // addresses, so the row has to say how many. A repository cannot know its
    // count without a scan, so it says what it is instead.
    if (source.kind == SourceKind::UrlList) {
        label += tr(" (%n address(es))", "", static_cast<int>(source.Urls().size()));
    } else if (source.kind == SourceKind::Repository) {
        label += tr(" (repository)");
    }
    return label;
}

void DialogPoolSources::reloadList(int selectId) {
    list_->clear();
    int row = 0;
    int i = 0;
    for (const int sourceID : dataManager->poolSourcesRepo->GetAllSourceIds()) {
        const auto source = dataManager->poolSourcesRepo->GetSource(sourceID);
        if (source == nullptr) continue;
        auto* item = new QListWidgetItem(labelFor(*source), list_);
        item->setData(Qt::UserRole, sourceID);
        // A disabled source stays visible but reads as inactive, so its servers
        // going stale is never a surprise.
        if (!source->enabled) item->setForeground(palette().brush(QPalette::Disabled, QPalette::Text));
        if (sourceID == selectId) row = i;
        ++i;
    }
    list_->setCurrentRow(row);
}

void DialogPoolSources::loadInto(const std::shared_ptr<PoolSource>& source) {
    current_ = source;
    if (source == nullptr) return;
    name_->setText(source->name);
    kind_->setCurrentIndex(kind_->findData(static_cast<int>(source->kind)));
    identity_->setCurrentIndex(qMax(0, identity_->findData(source->identity_id)));
    enabled_->setChecked(source->enabled);
    url_->clear();
    urls_->clear();
    links_->clear();
    repo_->clear();
    repoScan_->clear();
    switch (source->kind) {
        case SourceKind::Raw: links_->setPlainText(source->payload); break;
        case SourceKind::UrlList: urls_->setPlainText(source->payload); break;
        case SourceKind::Repository: repo_->setText(source->payload); break;
        default: url_->setText(source->payload); break;
    }
    status_->setText(describeStatus(*source));
    applyKindToForm();
}

void DialogPoolSources::commitCurrent() {
    dataManager->settingsRepo->pool_quarantine_hours = quarantineHours_->value();
    dataManager->settingsRepo->pool_run_plan_after_update = runPlanAfter_->isChecked();
    const int autoMode = autoUpdateMode_->currentData().toInt();
    if (autoMode == 1) {
        dataManager->settingsRepo->pool_auto_update_minutes = autoUpdateMinutes_->value();
        dataManager->settingsRepo->pool_auto_update_at.clear();
    } else if (autoMode == 2) {
        dataManager->settingsRepo->pool_auto_update_minutes = 0;
        dataManager->settingsRepo->pool_auto_update_at = autoUpdateAt_->time().toString(QStringLiteral("HH:mm"));
    } else {
        dataManager->settingsRepo->pool_auto_update_minutes = 0;
        dataManager->settingsRepo->pool_auto_update_at.clear();
    }
    dataManager->settingsRepo->Save();

    if (current_ == nullptr) return;
    current_->name = name_->text().trimmed();
    current_->kind = static_cast<SourceKind>(kind_->currentData().toInt());
    current_->identity_id = identity_->currentData().toInt();
    current_->enabled = enabled_->isChecked();
    switch (current_->kind) {
        case SourceKind::Raw: current_->payload = links_->toPlainText().trimmed(); break;
        case SourceKind::UrlList: current_->payload = urls_->toPlainText().trimmed(); break;
        case SourceKind::Repository: current_->payload = repo_->text().trimmed(); break;
        default: current_->payload = url_->text().trimmed(); break;
    }
    if (current_->name.isEmpty()) {
        current_->name = FormatDefaultSourceName(*current_);
    }
    dataManager->poolSourcesRepo->Save(current_);

    // The row carries the name and the address count, both of which have just
    // been edited. Repainting the one row beats reloading the list, which would
    // throw away the scroll position in a list of forty sources.
    for (int i = 0; i < list_->count(); ++i) {
        auto* item = list_->item(i);
        if (item->data(Qt::UserRole).toInt() != current_->id) continue;
        item->setText(labelFor(*current_));
        item->setForeground(current_->enabled ? palette().brush(QPalette::Active, QPalette::Text)
                                              : palette().brush(QPalette::Disabled, QPalette::Text));
        break;
    }
}

void DialogPoolSources::addSource() {
    commitCurrent();
    auto source = PoolSourcesRepo::NewSource();
    source->name = tr("New source");
    if (!dataManager->poolSourcesRepo->AddSource(source)) return;
    reloadList(source->id);
}

void DialogPoolSources::removeSource() {
    if (current_ == nullptr) return;
    const int id = current_->id;
    current_.reset();
    dataManager->poolSourcesRepo->DeleteSource(id);
    reloadList();
}
