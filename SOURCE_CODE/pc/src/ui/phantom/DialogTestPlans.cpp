#include "include/ui/phantom/DialogTestPlans.h"

#include "include/database/PipelinePlansRepo.h"
#include "include/database/ServiceChecksRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/entities/PipelinePlan.h"
#include "include/database/entities/ServiceCheck.h"
#include "include/global/Configs.hpp"
#include "include/global/Utils.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPushButton>
#include <QSet>
#include <QStringList>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace Configs;

namespace {
    // Human names for the stage types this build knows, in the order a new plan
    // gets them. Kept beside the editor rather than in the stages themselves: a
    // stage should not have to know how it is presented.
    //
    // v2: the single numeric parameter that used to live here is gone. Settings
    // are edited on a page of their own per stage type, because one number stopped
    // being enough the moment a stage took five of them.
    struct StageInfo {
        const char* type;
        const char* label;
    };

    // Marked against the dialog's own context rather than with QT_TR_NOOP:
    // this table sits in an anonymous namespace, where lupdate has no class to
    // attribute the strings to and drops them - leaving labels that look
    // translatable and never are. The lookups below are DialogTestPlans::tr,
    // so the context named here is the one they read from.
    const QList<StageInfo>& stageCatalogue() {
        static const QList<StageInfo> catalogue = {
            {"direct_ping", QT_TRANSLATE_NOOP("DialogTestPlans", "Direct ping")},
            {"chain_ping", QT_TRANSLATE_NOOP("DialogTestPlans", "Chained retry through the reference")},
            {"max_latency", QT_TRANSLATE_NOOP("DialogTestPlans", "Latency ceiling")},
            {"min_speed", QT_TRANSLATE_NOOP("DialogTestPlans", "Speed floor")},
            {"service_check", QT_TRANSLATE_NOOP("DialogTestPlans", "Service checks")},
        };
        return catalogue;
    }

    const StageInfo* infoFor(const QString& type) {
        for (const auto& info : stageCatalogue()) {
            if (type == QLatin1String(info.type)) return &info;
        }
        return nullptr;
    }

    constexpr int kMaxLatencyMin = 1;
    constexpr int kMaxLatencyMax = 60000;
} // namespace

DialogTestPlans::DialogTestPlans(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Test plans"));
    // Sized to hold the whole default plan plus the stage settings panel without
    // scrolling. The earlier 560 was set when the stage list was the only thing
    // on the right, and it now leaves the reorder buttons sitting on the table.
    resize(960, 780);
    buildUi();
    reloadList();
}

void DialogTestPlans::buildUi() {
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

    auto* planBox = new QGroupBox(tr("Plan"), this);
    auto* form = new QFormLayout(planBox);
    name_ = new QLineEdit(this);
    form->addRow(tr("Name"), name_);
    deleteRejected_ = new QCheckBox(tr("Delete rejected profiles instead of quarantining them"), this);
    deleteRejected_->setToolTip(tr(
        "Off by default. Quarantine keeps rejected profiles with the reason they were removed, so a "
        "run that judged wrongly can be undone."));
    form->addRow(QString(), deleteRejected_);

    // v2
    blacklistRejected_ = new QCheckBox(
        tr("Also blacklist rejected servers in their subscription, so the next update does not bring "
           "them back"),
        this);
    blacklistRejected_->setToolTip(tr(
        "Independent of the option above: quarantine plus a ban keeps the profile for the record "
        "while the subscription stops resupplying the server. Has no effect on the pool, which has "
        "sources rather than one subscription."));
    form->addRow(QString(), blacklistRejected_);

    rejectTiming_ = new QComboBox(this);
    rejectTiming_->addItem(tr("at the end"), RejectTiming::End);
    rejectTiming_->addItem(tr("after each stage"), RejectTiming::Stage);
    rejectTiming_->addItem(tr("as soon as known"), RejectTiming::Immediate);
    rejectTiming_->setToolTip(tr(
        "\"At the end\" is the only setting a cancelled run leaves untouched. The chained retry keeps "
        "its right to rescue either way, so for the usual direct ping + chained retry pair \"as soon "
        "as known\" behaves as \"after each stage\". Without a reference server, \"as soon as known\" "
        "is downgraded to \"after each stage\": immediate filing cannot be undone."));
    form->addRow(tr("File rejects"), rejectTiming_);

    isDefault_ = new QCheckBox(tr("Use this plan for groups left on \"Default plan\""), this);
    isDefault_->setToolTip(tr(
        "A group whose test plan is \"Default plan\" runs this one. Exactly one plan can be the "
        "default; ticking this takes it off whichever plan holds it now."));
    form->addRow(QString(), isDefault_);
    rightColumn->addWidget(planBox);

    auto* stagesBox = new QGroupBox(tr("Stages, in order"), this);
    auto* stagesLayout = new QVBoxLayout(stagesBox);
    stages_ = new QTableWidget(this);
    stages_->setColumnCount(3);
    stages_->setHorizontalHeaderLabels({tr("On"), tr("Stage"), tr("Setting")});
    stages_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    stages_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    stages_->verticalHeader()->setVisible(false);
    stages_->setSelectionBehavior(QAbstractItemView::SelectRows);
    stages_->setSelectionMode(QAbstractItemView::SingleSelection);
    // Tall enough for the whole shipped plan. A plan the reader has to scroll
    // through hides the very thing this table exists to show - the order of the
    // stages - and there are only ever a handful of them.
    stages_->setMinimumHeight(170);
    stagesLayout->addWidget(stages_);

    auto* orderButtons = new QHBoxLayout();
    auto* upButton = new QPushButton(tr("Move up"), this);
    auto* downButton = new QPushButton(tr("Move down"), this);
    // v2: the keyboard equivalents. Reordering is the thing this table is for, and
    // reaching for the mouse between every two rows is what made it feel clumsy.
    upButton->setShortcut(QKeySequence(QStringLiteral("Ctrl+Up")));
    downButton->setShortcut(QKeySequence(QStringLiteral("Ctrl+Down")));
    upButton->setToolTip(tr("Ctrl+Up"));
    downButton->setToolTip(tr("Ctrl+Down"));
    orderButtons->addWidget(upButton);
    orderButtons->addWidget(downButton);
    orderButtons->addStretch();
    stagesLayout->addLayout(orderButtons);
    rightColumn->addWidget(stagesBox, 1);

    // v2: the settings of whichever stage is selected.
    auto* settingsBox = new QGroupBox(tr("Settings of the selected stage"), this);
    auto* settingsLayout = new QVBoxLayout(settingsBox);
    stagePages_ = new QStackedWidget(this);
    settingsLayout->addWidget(stagePages_);
    rightColumn->addWidget(settingsBox);
    buildStagePages();

    auto* note = new QLabel(
        tr("Chained retry only has work to do on servers the direct ping already failed, so it "
           "belongs after it. The speed floor belongs last: it is the most expensive stage and it "
           "measures one server at a time."),
        this);
    note->setWordWrap(true);
    note->setEnabled(false);
    rightColumn->addWidget(note);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, [this] {
        commitCurrent();
        accept();
    });
    rightColumn->addWidget(buttons);
    root->addLayout(rightColumn, 2);

    // Applied at once, not on close: the flag belongs to the set of plans
    // rather than to this one, and the list marker has to agree with it.
    connect(isDefault_, &QCheckBox::clicked, this, [this](bool on) {
        if (current_ == nullptr || !on) return;
        const int planID = current_->id;
        commitCurrent();
        dataManager->pipelinePlansRepo->SetDefaultPlan(planID);
        reloadList(planID);
    });

    connect(addButton, &QPushButton::clicked, this, &DialogTestPlans::addPlan);
    connect(removeButton, &QPushButton::clicked, this, &DialogTestPlans::removePlan);
    connect(upButton, &QPushButton::clicked, this, [this] { moveStage(-1); });
    connect(downButton, &QPushButton::clicked, this, [this] { moveStage(1); });
    connect(stages_, &QTableWidget::currentCellChanged, this,
            [this](int row, int, int, int) { showStagePageFor(row); });
    connect(list_, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem* now, QListWidgetItem* before) {
                if (before != nullptr) commitCurrent();
                if (now == nullptr) return;
                loadInto(dataManager->pipelinePlansRepo->GetPlan(now->data(Qt::UserRole).toInt()));
            });
}

void DialogTestPlans::buildStagePages() {
    // Page 0: the stages with nothing to configure, and the fallback for a type
    // this build does not know.
    auto* empty = new QWidget(stagePages_);
    auto* emptyLayout = new QVBoxLayout(empty);
    auto* emptyNote = new QLabel(
        tr("This stage has no settings of its own: the probe timeout and how many probes run at "
           "once are the global test settings."),
        empty);
    emptyNote->setWordWrap(true);
    emptyNote->setEnabled(false);
    emptyLayout->addWidget(emptyNote);
    emptyLayout->addStretch();
    emptyStagePage_ = stagePages_->addWidget(empty);
    stagePageOf_.insert(QStringLiteral("direct_ping"), emptyStagePage_);
    stagePageOf_.insert(QStringLiteral("chain_ping"), emptyStagePage_);

    // Latency ceiling.
    {
        auto* page = new QWidget(stagePages_);
        auto* form = new QFormLayout(page);
        maxLatency_ = new QSpinBox(page);
        maxLatency_->setRange(kMaxLatencyMin, kMaxLatencyMax);
        maxLatency_->setSuffix(tr(" ms"));
        maxLatency_->setToolTip(tr(
            "Servers that answered more slowly than this are rejected. Servers that were never "
            "measured pass: reachability is the ping stage's job."));
        form->addRow(tr("Maximum, ms"), maxLatency_);
        stagePageOf_.insert(QStringLiteral("max_latency"), stagePages_->addWidget(page));
        connect(maxLatency_, &QSpinBox::valueChanged, this, [this](int value) {
            setStageParam(QStringLiteral("max_latency"), QStringLiteral("max_ms"), value);
        });
    }

    // Speed floor.
    {
        auto* page = new QWidget(stagePages_);
        auto* form = new QFormLayout(page);

        minDlMbps_ = new QSpinBox(page);
        minDlMbps_->setRange(0, 10000);
        minDlMbps_->setSuffix(tr(" Mbps"));
        minDlMbps_->setSpecialValueText(tr("do not check"));
        minDlMbps_->setToolTip(tr(
            "Servers whose download is slower than this are rejected. Zero means the download is "
            "not checked; with both thresholds at zero the stage measures nothing."));
        form->addRow(tr("Download at least"), minDlMbps_);

        minUlMbps_ = new QSpinBox(page);
        minUlMbps_->setRange(0, 10000);
        minUlMbps_->setSuffix(tr(" Mbps"));
        minUlMbps_->setSpecialValueText(tr("do not check"));
        minUlMbps_->setToolTip(tr(
            "Upload can only be measured in the speedtest.net mode; a plain download leaves it "
            "unmeasured, and the stage says so in its note rather than rejecting everyone."));
        form->addRow(tr("Upload at least"), minUlMbps_);

        speedMode_ = new QComboBox(page);
        speedMode_->addItem(tr("plain download (simple_dl_url)"), QStringLiteral("simple"));
        speedMode_->addItem(tr("speedtest.net"), QStringLiteral("full"));
        speedMode_->setToolTip(tr(
            "The plain download uses the URL from the global speed-test settings and is the default: "
            "speedtest.net picks a server of its own, and a bad route to that server is not evidence "
            "against the one being tested."));
        form->addRow(tr("Mode"), speedMode_);

        speedTimeout_ = new QSpinBox(page);
        speedTimeout_->setRange(0, 600000);
        speedTimeout_->setSingleStep(500);
        speedTimeout_->setSuffix(tr(" ms"));
        speedTimeout_->setSpecialValueText(tr("global setting"));
        speedTimeout_->setToolTip(tr("Per profile. Zero uses the global speed-test timeout."));
        form->addRow(tr("Timeout"), speedTimeout_);

        speedMaxCandidates_ = new QSpinBox(page);
        speedMaxCandidates_->setRange(0, 1000000);
        speedMaxCandidates_->setSpecialValueText(tr("no limit"));
        speedMaxCandidates_->setToolTip(tr(
            "If more candidates than this reach the stage, it is skipped and says so in the report. "
            "The safety catch for a scheduled run: this stage measures one server at a time."));
        form->addRow(tr("Skip above"), speedMaxCandidates_);

        speedEstimate_ = new QLabel(page);
        speedEstimate_->setWordWrap(true);
        speedEstimate_->setEnabled(false);
        form->addRow(QString(), speedEstimate_);

        stagePageOf_.insert(QStringLiteral("min_speed"), stagePages_->addWidget(page));

        connect(minDlMbps_, &QSpinBox::valueChanged, this, [this](int value) {
            setStageParam(QStringLiteral("min_speed"), QStringLiteral("min_dl_mbps"), value);
        });
        connect(minUlMbps_, &QSpinBox::valueChanged, this, [this](int value) {
            setStageParam(QStringLiteral("min_speed"), QStringLiteral("min_ul_mbps"), value);
        });
        connect(speedMode_, &QComboBox::currentIndexChanged, this, [this](int) {
            setStageParam(QStringLiteral("min_speed"), QStringLiteral("mode"),
                          speedMode_->currentData().toString());
        });
        connect(speedTimeout_, &QSpinBox::valueChanged, this, [this](int value) {
            setStageParam(QStringLiteral("min_speed"), QStringLiteral("timeout_ms"), value);
            refreshSpeedEstimate();
        });
        connect(speedMaxCandidates_, &QSpinBox::valueChanged, this, [this](int value) {
            setStageParam(QStringLiteral("min_speed"), QStringLiteral("max_candidates"), value);
            refreshSpeedEstimate();
        });
    }

    // Service checks - the panel that already existed, moved onto a page.
    {
        auto* page = new QWidget(stagePages_);
        auto* checksLayout = new QVBoxLayout(page);
        auto* checksNote = new QLabel(
            tr("Servers that answer a ticked check with a region block are rejected. Checks are edited "
               "in Groups → Service checks."),
            page);
        checksNote->setWordWrap(true);
        checksNote->setEnabled(false);
        checksLayout->addWidget(checksNote);
        checks_ = new QListWidget(page);
        checks_->setMaximumHeight(110);
        checksLayout->addWidget(checks_);
        rejectUnreachable_ = new QCheckBox(tr("Also reject servers that could not reach the service at all"), page);
        rejectUnreachable_->setToolTip(tr(
            "Off by default. A service can be down, slow or blocking the probe for reasons that say "
            "nothing about the server being tested."));
        checksLayout->addWidget(rejectUnreachable_);

        auto* concurrencyRow = new QHBoxLayout();
        concurrencyRow->addWidget(new QLabel(tr("Probes at once:"), page));
        concurrency_ = new QSpinBox(page);
        concurrency_->setRange(0, 512);
        concurrency_->setSpecialValueText(tr("global setting"));
        concurrency_->setToolTip(tr(
            "How many service probes run in parallel, for this stage only. The global test "
            "concurrency is sized for URL tests against many different servers; a service check "
            "sends all of its requests to one provider, and a check carrying an API key spends that "
            "key's quota. Lower this when the answers start coming back rate-limited."));
        concurrencyRow->addWidget(concurrency_);
        concurrencyRow->addStretch();
        checksLayout->addLayout(concurrencyRow);

        stagePageOf_.insert(QStringLiteral("service_check"), stagePages_->addWidget(page));
    }

    // Ticking a check has to show up in the stage table straight away: the
    // table is where the reader looks to see what the plan does.
    connect(checks_, &QListWidget::itemChanged, this, [this] {
        if (current_ == nullptr || loading_) return;
        readServiceChecks(current_);
        refreshSummary(QStringLiteral("service_check"));
    });
    connect(rejectUnreachable_, &QCheckBox::toggled, this, [this] {
        if (current_ == nullptr || loading_) return;
        readServiceChecks(current_);
    });
    connect(concurrency_, &QSpinBox::valueChanged, this, [this] {
        if (current_ == nullptr || loading_) return;
        readServiceChecks(current_);
    });
}

void DialogTestPlans::reloadList(int selectId) {
    list_->blockSignals(true);
    list_->clear();
    // Which one is the default has to be visible from the list itself: it is
    // the plan every group left on "Default plan" runs, and before this there
    // was nothing anywhere that said which one that was.
    const int defaultID = dataManager->pipelinePlansRepo->DefaultPlanID();
    for (const int planID : dataManager->pipelinePlansRepo->GetAllPlanIds()) {
        const auto plan = dataManager->pipelinePlansRepo->GetPlan(planID);
        if (plan == nullptr) continue;
        const bool isDefault = planID == defaultID;
        auto* item = new QListWidgetItem(isDefault ? plan->name + QStringLiteral(" ★") : plan->name, list_);
        item->setData(Qt::UserRole, planID);
        if (isDefault) item->setToolTip(tr("Runs for every group left on \"Default plan\""));
    }
    list_->blockSignals(false);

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

// v2
void DialogTestPlans::ensureCatalogueStages(const std::shared_ptr<PipelinePlan>& plan) const {
    if (plan == nullptr) return;
    QSet<QString> present;
    for (const auto& stage : plan->stages) present.insert(stage.type);

    // Only the missing ones, appended in catalogue order, with the defaults from
    // the shipped plan so that ticking the box is enough to make them do
    // something. Order is the user's: an existing plan's steps are not reshuffled.
    const auto shipped = PipelinePlan::Default();
    for (const auto& info : stageCatalogue()) {
        const auto type = QString::fromLatin1(info.type);
        if (present.contains(type)) continue;
        PlanStage added;
        added.type = type;
        added.enabled = false;
        for (const auto& reference : shipped.stages) {
            if (reference.type == type) { added.params = reference.params; break; }
        }
        plan->stages.append(added);
    }
}

namespace {
    // What the "Setting" column shows: a summary, read-only, because the real
    // controls are on the page below.
    QString summaryOf(const PlanStage& stage) {
        if (stage.type == QLatin1String("max_latency")) {
            const int ceiling = stage.params["max_ms"].toInt(0);
            return ceiling > 0 ? DialogTestPlans::tr("at most %1 ms").arg(ceiling)
                               : DialogTestPlans::tr("no ceiling");
        }
        if (stage.type == QLatin1String("min_speed")) {
            const int dl = stage.params["min_dl_mbps"].toInt(0);
            const int ul = stage.params["min_ul_mbps"].toInt(0);
            if (dl <= 0 && ul <= 0) return DialogTestPlans::tr("no floor");
            QStringList parts;
            if (dl > 0) parts << DialogTestPlans::tr("↓ %1 Mbps").arg(dl);
            if (ul > 0) parts << DialogTestPlans::tr("↑ %1 Mbps").arg(ul);
            parts << (stage.params["mode"].toString(QStringLiteral("simple")) == QLatin1String("full")
                          ? DialogTestPlans::tr("speedtest.net")
                          : DialogTestPlans::tr("plain download"));
            return parts.join(QStringLiteral(", "));
        }
        if (stage.type == QLatin1String("service_check")) {
            QStringList names;
            for (const auto entry : stage.params["check_ids"].toArray()) {
                const auto check = dataManager->serviceChecksRepo->GetCheck(entry.toInt(-1));
                if (check != nullptr) names << check->name;
            }
            return names.isEmpty() ? DialogTestPlans::tr("no check selected") : names.join(QStringLiteral(", "));
        }
        return {};
    }
} // namespace

void DialogTestPlans::fillStages(const std::shared_ptr<PipelinePlan>& plan) const {
    stages_->setRowCount(static_cast<int>(plan->stages.size()));
    int row = 0;
    for (const auto& stage : plan->stages) {
        const auto* info = infoFor(stage.type);

        auto* enabled = new QTableWidgetItem();
        enabled->setCheckState(stage.enabled ? Qt::Checked : Qt::Unchecked);
        enabled->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        stages_->setItem(row, 0, enabled);

        auto* label = new QTableWidgetItem(info != nullptr ? tr(info->label) : stage.type);
        label->setFlags(label->flags() & ~Qt::ItemIsEditable);
        label->setData(Qt::UserRole, stage.type);
        stages_->setItem(row, 1, label);

        // v2: a summary only. Nothing is typed into the table any more - the page
        // below is where a setting is changed, which is what lets a stage have
        // five of them.
        auto* setting = new QTableWidgetItem(summaryOf(stage));
        setting->setFlags(setting->flags() & ~Qt::ItemIsEditable);
        stages_->setItem(row, 2, setting);
        ++row;
    }
}

void DialogTestPlans::readStages(const std::shared_ptr<PipelinePlan>& plan) const {
    QList<PlanStage> stages;
    for (int row = 0; row < stages_->rowCount(); ++row) {
        const auto* labelItem = stages_->item(row, 1);
        const auto* enabledItem = stages_->item(row, 0);
        if (labelItem == nullptr || enabledItem == nullptr) continue;

        PlanStage stage;
        stage.type = labelItem->data(Qt::UserRole).toString();
        stage.enabled = enabledItem->checkState() == Qt::Checked;

        // Parameters are carried over from the plan rather than read back out of
        // the table: the controls write straight into the plan as they are edited,
        // and a plan may also carry parameters this build knows nothing about.
        for (const auto& existing : plan->stages) {
            if (existing.type == stage.type) { stage.params = existing.params; break; }
        }
        stages.append(stage);
    }
    plan->stages = stages;
}

// v2
void DialogTestPlans::setStageParam(const QString& type, const QString& key, const QJsonValue& value) {
    if (current_ == nullptr || loading_) return;
    for (auto& stage : current_->stages) {
        if (stage.type != type) continue;
        auto params = stage.params;
        params[key] = value;
        stage.params = params;
        break;
    }
    refreshSummary(type);
}

// v2
void DialogTestPlans::refreshSummary(const QString& type) const {
    if (current_ == nullptr) return;
    for (const auto& stage : current_->stages) {
        if (stage.type != type) continue;
        for (int row = 0; row < stages_->rowCount(); ++row) {
            const auto* label = stages_->item(row, 1);
            if (label == nullptr || label->data(Qt::UserRole).toString() != type) continue;
            if (auto* setting = stages_->item(row, 2); setting != nullptr) {
                setting->setText(summaryOf(stage));
            }
            break;
        }
        break;
    }
}

// v2
void DialogTestPlans::refreshSpeedEstimate() const {
    if (speedEstimate_ == nullptr) return;
    const int timeout = speedTimeout_->value() > 0 ? speedTimeout_->value()
                                                   : dataManager->settingsRepo->speed_test_timeout_ms;
    const int limit = speedMaxCandidates_->value();
    // Costed against the limit when there is one, because that is the worst case
    // the user has actually agreed to.
    const int sample = limit > 0 ? limit : 100;
    speedEstimate_->setText(
        tr("One server at a time: %1 s per profile, so %2 profiles take up to %3 min.")
            .arg(timeout / 1000.0, 0, 'f', 1)
            .arg(sample)
            .arg(static_cast<double>(sample) * timeout / 60000.0, 0, 'f', 1));
}

// v2
void DialogTestPlans::fillStagePage(const QString& type) {
    if (current_ == nullptr) return;
    const PlanStage* stage = nullptr;
    for (const auto& candidate : current_->stages) {
        if (candidate.type == type) { stage = &candidate; break; }
    }
    if (stage == nullptr) return;

    // Populating fires the controls' own signals, and letting those through would
    // write the page back into the plan while it is still half-filled.
    const bool wasLoading = loading_;
    loading_ = true;
    if (type == QLatin1String("max_latency")) {
        const int ceiling = stage->params["max_ms"].toInt(0);
        maxLatency_->setValue(qBound(kMaxLatencyMin, ceiling > 0 ? ceiling : 500, kMaxLatencyMax));
    } else if (type == QLatin1String("min_speed")) {
        minDlMbps_->setValue(stage->params["min_dl_mbps"].toInt(0));
        minUlMbps_->setValue(stage->params["min_ul_mbps"].toInt(0));
        const int modeIndex =
            speedMode_->findData(stage->params["mode"].toString(QStringLiteral("simple")));
        speedMode_->setCurrentIndex(modeIndex >= 0 ? modeIndex : 0);
        speedTimeout_->setValue(stage->params["timeout_ms"].toInt(0));
        speedMaxCandidates_->setValue(stage->params["max_candidates"].toInt(0));
        refreshSpeedEstimate();
    } else if (type == QLatin1String("service_check")) {
        fillServiceChecks(current_);
    }
    loading_ = wasLoading;
}

// v2
void DialogTestPlans::showStagePageFor(int row) {
    if (stagePages_ == nullptr) return;
    const auto* label = row >= 0 ? stages_->item(row, 1) : nullptr;
    const auto type = label == nullptr ? QString() : label->data(Qt::UserRole).toString();
    fillStagePage(type);
    stagePages_->setCurrentIndex(stagePageOf_.value(type, emptyStagePage_));
}

void DialogTestPlans::fillServiceChecks(const std::shared_ptr<PipelinePlan>& plan) const {
    const PlanStage* stage = nullptr;
    for (const auto& candidate : plan->stages) {
        if (candidate.type == "service_check") {
            stage = &candidate;
            break;
        }
    }

    QSet<int> selected;
    if (stage != nullptr) {
        for (const auto entry : stage->params["check_ids"].toArray()) selected.insert(entry.toInt(-1));
    }
    // A plan whose stage list has no service-check step has nothing here to
    // configure, and an enabled panel would suggest otherwise.
    checks_->setEnabled(stage != nullptr);
    rejectUnreachable_->setEnabled(stage != nullptr);
    concurrency_->setEnabled(stage != nullptr);
    concurrency_->setValue(stage != nullptr ? stage->params["concurrency"].toInt(0) : 0);

    // Populating fires itemChanged per row; letting that through would write
    // the half-filled list straight back into the plan.
    const QSignalBlocker blocker(checks_);
    checks_->clear();
    rejectUnreachable_->setChecked(stage != nullptr && stage->params["reject_unreachable"].toBool(false));

    for (const int checkID : dataManager->serviceChecksRepo->GetAllCheckIds()) {
        const auto check = dataManager->serviceChecksRepo->GetCheck(checkID);
        if (check == nullptr) continue;
        auto* item = new QListWidgetItem(check->name, checks_);
        item->setData(Qt::UserRole, checkID);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(selected.contains(checkID) ? Qt::Checked : Qt::Unchecked);
    }
}

void DialogTestPlans::readServiceChecks(const std::shared_ptr<PipelinePlan>& plan) const {
    if (!checks_->isEnabled()) return;

    QJsonArray checkIDs;
    for (int row = 0; row < checks_->count(); ++row) {
        const auto* item = checks_->item(row);
        if (item != nullptr && item->checkState() == Qt::Checked) {
            checkIDs.append(item->data(Qt::UserRole).toInt());
        }
    }

    for (auto& stage : plan->stages) {
        if (stage.type != "service_check") continue;
        auto params = stage.params;
        params["check_ids"] = checkIDs;
        params["reject_unreachable"] = rejectUnreachable_->isChecked();
        params["concurrency"] = concurrency_->value();
        stage.params = params;
    }
}

void DialogTestPlans::moveStage(int delta) {
    const int row = stages_->currentRow();
    const int target = row + delta;
    if (row < 0 || target < 0 || target >= stages_->rowCount()) return;
    if (current_ == nullptr) return;

    // readStages rebuilds the stage list from the table, so it runs before the
    // swap; the parameters it carries over live on the plan, which the controls
    // have been writing into all along.
    readStages(current_);
    current_->stages.swapItemsAt(row, target);
    fillStages(current_);
    stages_->setCurrentCell(target, 1);
}

void DialogTestPlans::loadInto(const std::shared_ptr<PipelinePlan>& plan) {
    current_ = plan;
    if (plan == nullptr) return;

    // v2: a plan from an older build has no speed-floor step, and nothing else
    // would ever give it one. Added disabled, so the plan keeps doing what it did.
    ensureCatalogueStages(plan);

    loading_ = true;
    name_->setText(plan->name);
    deleteRejected_->setChecked(plan->delete_rejected);
    blacklistRejected_->setChecked(plan->blacklist_rejected);
    const int timingIndex = rejectTiming_->findData(RejectTiming::Sanitise(plan->reject_timing));
    rejectTiming_->setCurrentIndex(timingIndex >= 0 ? timingIndex : 0);
    // A database written before the flag existed has no plan carrying it, and
    // the old rule - the lowest id - is what still decides; showing that plan as
    // the default is the truth, so it is read back from the repository rather
    // than from the flag alone.
    const bool isDefault = plan->id == dataManager->pipelinePlansRepo->DefaultPlanID();
    isDefault_->setChecked(isDefault);
    // Unticking would leave no default at all. Another plan takes it over by
    // being ticked itself.
    isDefault_->setEnabled(!isDefault);
    // The service-check panel is filled here, for this plan, whether or not its
    // row is ever selected: commitCurrent reads the panel back unconditionally,
    // and a panel still holding the previous plan's ticks - or nothing, on a
    // fresh dialog - would be written over this plan's checks on Close.
    fillServiceChecks(plan);
    loading_ = false;

    fillStages(plan);
    if (stages_->rowCount() > 0 && stages_->currentRow() < 0) stages_->setCurrentCell(0, 1);
    showStagePageFor(stages_->currentRow());
}

void DialogTestPlans::commitCurrent() {
    if (current_ == nullptr) return;
    current_->name = name_->text().trimmed();
    if (current_->name.isEmpty()) current_->name = tr("Unnamed plan");
    current_->delete_rejected = deleteRejected_->isChecked();
    // v2
    current_->blacklist_rejected = blacklistRejected_->isChecked();
    current_->reject_timing = RejectTiming::Sanitise(rejectTiming_->currentData().toString());
    readServiceChecks(current_);
    readStages(current_);
    dataManager->pipelinePlansRepo->Save(current_);
}

void DialogTestPlans::addPlan() {
    commitCurrent();
    QList<int> defaultChecks;
    if (const int aiStudioID = dataManager->serviceChecksRepo->BuiltinAiStudioID(); aiStudioID >= 0) {
        defaultChecks.append(aiStudioID);
    }
    auto plan = std::make_shared<PipelinePlan>(PipelinePlan::Default(defaultChecks));
    plan->id = -1;
    plan->name = tr("New plan");
    if (!dataManager->pipelinePlansRepo->AddPlan(plan)) return;
    reloadList(plan->id);
}

void DialogTestPlans::removePlan() {
    if (current_ == nullptr) return;
    if (dataManager->pipelinePlansRepo->GetAllPlanIds().size() <= 1) {
        MessageBoxWarning(software_name,
                          tr("The last plan cannot be deleted: subscriptions fall back to it."));
        return;
    }
    const int id = current_->id;
    current_.reset();
    dataManager->pipelinePlansRepo->DeletePlan(id);
    reloadList();
}
