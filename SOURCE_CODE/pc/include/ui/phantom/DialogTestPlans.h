#pragma once

#include <QDialog>
#include <QHash>
#include <QJsonValue>
#include <QString>
#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QSpinBox;
class QStackedWidget;
class QTableWidget;

namespace Configs {
    class PipelinePlan;
}

// Editor for the test pipelines: which stages run, in what order, with what
// settings. Stage order is the plan's own list, so moving a row changes what
// the run does rather than only how it is displayed.
class DialogTestPlans : public QDialog {
    Q_OBJECT

public:
    explicit DialogTestPlans(QWidget* parent = nullptr);

private:
    void buildUi();
    void reloadList(int selectId = -1);
    void loadInto(const std::shared_ptr<Configs::PipelinePlan>& plan);
    void commitCurrent();
    void addPlan();
    void removePlan();
    void moveStage(int delta);

    void fillStages(const std::shared_ptr<Configs::PipelinePlan>& plan) const;
    void readStages(const std::shared_ptr<Configs::PipelinePlan>& plan) const;

    // The service-check stage is configured by a panel of its own rather than
    // by a cell in the stage table: what it takes is a set of checks, and a
    // one-line cell cannot offer a set without turning into a parser.
    void fillServiceChecks(const std::shared_ptr<Configs::PipelinePlan>& plan) const;
    void readServiceChecks(const std::shared_ptr<Configs::PipelinePlan>& plan) const;

    // v2: one settings page per stage type, shown for whichever row is selected.
    // One number per stage stopped being enough with the speed floor, which takes
    // two thresholds, a mode, a timeout and a candidate limit - and a cell that
    // held all five would be a parser with a text field for a face.
    void buildStagePages();
    void showStagePageFor(int row);
    void fillStagePage(const QString& type);
    // Writes one value into the named stage's params and refreshes its summary
    // cell. Called as the controls are edited rather than on close, so switching
    // rows cannot lose an edit.
    void setStageParam(const QString& type, const QString& key, const QJsonValue& value);
    void refreshSummary(const QString& type) const;
    void refreshSpeedEstimate() const;
    // Adds any catalogue stage the plan does not have yet, disabled and with its
    // default parameters. A plan written before a stage existed would otherwise
    // be uneditable for it, and the runner is deliberately not the place to do
    // this: it executes what the plan says.
    void ensureCatalogueStages(const std::shared_ptr<Configs::PipelinePlan>& plan) const;

    QListWidget* list_ = nullptr;
    QLineEdit* name_ = nullptr;
    QCheckBox* deleteRejected_ = nullptr;
    // v2: also ban rejected servers in the subscription they came from.
    QCheckBox* blacklistRejected_ = nullptr;
    // v2: when rejects are filed - at the end, after each stage, or as soon as
    // each verdict is known.
    QComboBox* rejectTiming_ = nullptr;
    // Which plan a group left on "Default plan" runs. Applied on the spot
    // rather than on close: it is a choice between plans, so leaving two of
    // them ticked while the dialog is open would be a state with no meaning.
    QCheckBox* isDefault_ = nullptr;
    QTableWidget* stages_ = nullptr;
    QListWidget* checks_ = nullptr;
    QCheckBox* rejectUnreachable_ = nullptr;
    // 0 means "use the global test concurrency". A service check aims every
    // request at one provider, so the global number - sized for probing many
    // different servers at once - is the wrong one whenever that provider
    // counts requests.
    QSpinBox* concurrency_ = nullptr;

    // v2: the per-stage settings pages.
    QStackedWidget* stagePages_ = nullptr;
    QHash<QString, int> stagePageOf_;
    int emptyStagePage_ = 0;
    QSpinBox* maxLatency_ = nullptr;
    QSpinBox* minDlMbps_ = nullptr;
    QSpinBox* minUlMbps_ = nullptr;
    QComboBox* speedMode_ = nullptr;
    QSpinBox* speedTimeout_ = nullptr;
    QSpinBox* speedMaxCandidates_ = nullptr;
    QLabel* speedEstimate_ = nullptr;

    // Set while the controls are being populated, so the writes that fire from
    // their signals do not save a half-filled page back into the plan.
    bool loading_ = false;

    std::shared_ptr<Configs::PipelinePlan> current_;
};
