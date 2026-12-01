#pragma once

#include <QDialog>
#include <QString>
#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QSpinBox;
class QStackedWidget;
class QTimeEdit;
class QWidget;

namespace Configs {
    class PoolSource;
}

// Editor for the pool's sources: single subscription URLs, lists of them under
// one name, and blocks of pasted share links, plus the two settings that govern
// a refresh.
//
// The refresh itself is not started here. It performs network requests and can
// be followed by a full test run, so the dialog only records that the user
// asked for one and lets the main window - which owns the log, the threads and
// the pipeline - carry it out after this closes.
class DialogPoolSources : public QDialog {
    Q_OBJECT

public:
    explicit DialogPoolSources(QWidget* parent = nullptr);

    [[nodiscard]] bool RefreshRequested() const { return refreshRequested_; }

private:
    void buildUi();
    // Row text: the name, plus what a single row stands for when it stands for
    // more than one address.
    [[nodiscard]] QString labelFor(const Configs::PoolSource& source) const;
    void reloadList(int selectId = -1);
    void loadInto(const std::shared_ptr<Configs::PoolSource>& source);
    void commitCurrent();
    void addSource();
    void removeSource();
    void applyKindToForm() const;
    QWidget* buildRepoPage();
    void scanRepository();

    QListWidget* list_ = nullptr;
    QLineEdit* name_ = nullptr;
    QComboBox* kind_ = nullptr;
    QComboBox* identity_ = nullptr;
    QCheckBox* enabled_ = nullptr;
    QStackedWidget* payload_ = nullptr;
    QLineEdit* url_ = nullptr;
    QPlainTextEdit* urls_ = nullptr;
    QPlainTextEdit* links_ = nullptr;
    QLineEdit* repo_ = nullptr;
    QLabel* repoScan_ = nullptr;
    QLabel* status_ = nullptr;
    QCheckBox* runPlanAfter_ = nullptr;
    QSpinBox* quarantineHours_ = nullptr;
    QComboBox* autoUpdateMode_ = nullptr;
    QSpinBox* autoUpdateMinutes_ = nullptr;
    QTimeEdit* autoUpdateAt_ = nullptr;

    std::shared_ptr<Configs::PoolSource> current_;
    bool refreshRequested_ = false;
};
