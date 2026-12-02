#pragma once

#include "include/ui/utils/ProfilesFilterProxyModel.h"

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QToolButton;

// Compact Sort + Multi-Criteria Quick Filter bar placed directly above
// profilesTableView. Mirrors and syncs with ProfilesTableFilterHeader via
// ProfilesFilterProxyModel::FilterState.
class ProfilesQuickFilterBar : public QWidget {
    Q_OBJECT

public:
    enum class SortPreset : int {
        Compliance = 0,
        Latency = 1,
        DownloadSpeed = 2,
        UploadSpeed = 3,
        DirectPing = 4,
        ChainPing = 5,
        Services = 6,
        Country = 7,
        Source = 8,
        Name = 9,
        Address = 10,
        Type = 11,
    };

    enum class StageFilter : int {
        Any = 0,
        Passed = 1,
        Failed = 2,
        Untested = 3,
    };

    explicit ProfilesQuickFilterBar(QWidget *parent = nullptr);

    ProfilesFilterProxyModel::FilterState filterState() const;
    void setFilterState(const ProfilesFilterProxyModel::FilterState &state);

    void setCountries(const QStringList &countries);
    void setSources(const QList<QPair<QString, int>> &sources);
    void setCounts(int shownCount, int totalCount);

    void syncSortSelection(SortPreset preset, bool descending);
    void setExpanded(bool expanded);
    bool isExpanded() const { return m_expanded; }

signals:
    void filterStateChanged(const ProfilesFilterProxyModel::FilterState &state);
    void sortTriggered(int preset, bool descending);
    void expandedToggled(bool expanded);
    void resetRequested();

private:
    void emitFilterChanged();
    void updateStageButton(QPushButton *btn, const QString &label, StageFilter state);
    void updateSortDirButton();
    void updateResetEnabled();

    static StageFilter nextStage(StageFilter cur);
    static QString stageToken(StageFilter stage);

    ProfilesFilterProxyModel::FilterState m_baseState;

    // Row 1 controls (always visible)
    QComboBox *m_sortCombo = nullptr;
    QToolButton *m_sortDirBtn = nullptr;
    bool m_sortDescending = false;

    QPushButton *m_pingBtn = nullptr;
    QPushButton *m_chainBtn = nullptr;
    QPushButton *m_speedBtn = nullptr;
    QPushButton *m_servicesBtn = nullptr;
    StageFilter m_pingStage = StageFilter::Any;
    StageFilter m_chainStage = StageFilter::Any;
    StageFilter m_speedStage = StageFilter::Any;
    StageFilter m_servicesStage = StageFilter::Any;

    QPushButton *m_moreFiltersBtn = nullptr;
    QPushButton *m_resetBtn = nullptr;
    QLabel *m_countLabel = nullptr;

    // Row 2 controls (expanded multi-filter inputs)
    QWidget *m_row2Widget = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QComboBox *m_statusCombo = nullptr;
    QComboBox *m_countryCombo = nullptr;
    QComboBox *m_sourceCombo = nullptr;
    QLineEdit *m_maxPingEdit = nullptr;
    QLineEdit *m_minDlEdit = nullptr;
    QLineEdit *m_minUlEdit = nullptr;

    bool m_expanded = false;
};
