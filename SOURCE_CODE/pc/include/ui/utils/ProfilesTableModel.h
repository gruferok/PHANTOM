#pragma once

#include <QAbstractTableModel>
#include <QList>
#include <QHash>
#include <QPair>
#include <QStringList>
#include <QColor>
#include <memory>
#include <vector>

#include "include/testing/MarkerFilter.h"

namespace Configs {
    class Profile;
}

// On-demand profile list model with configurable LRU cache.
// Holds only profile IDs; cell data is loaded via ProfilesRepo when requested.
class ProfilesTableModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum { ProfileIdRole = Qt::UserRole };

    struct SourceEntry {
        QString name;
        QString detail;
    };

    // Column order of the proxy table. Everything that indexes the table by
    // column (sorting, header menus, saved widths, the filter header) refers to
    // these instead of raw numbers.
    enum Column {
        ColType = 0,
        ColAddress,
        ColName,
        ColTestResult,
        ColTraffic,
        // Which pool source a server came from. Empty for anything the pool does not track,
        // which is every profile in an ordinary subscription group. Appended rather than
        // inserted: saved column widths are indexed by these values.
        ColSource,
        // Persistent pipeline outcomes. Appended for the same saved-width
        // compatibility reason as ColSource.
        ColTestMarkers,
        // Dedicated criteria & telemetry columns (matching web matrix columns).
        ColCountry,
        ColCompliance,
        ColPing,
        ColChain,
        ColDownload,
        ColUpload,
        ColServices,
        ColumnCount,
    };

    // Filterable fields, held in memory so filtering never pages profiles in one
    // at a time through the LRU cache below.
    struct FilterKey {
        QString type;
        QString address;
        QString name;
        QString country;
        QString displayTestResult;
        QString source;
        QString sourceDetail;
        int port = 0;
        int latency = 0;
        qint64 dlBps = 0;
        qint64 ulBps = 0;
        std::vector<Configs::MarkerSnapshot> markers;
    };

    explicit ProfilesTableModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    Qt::DropActions supportedDropActions() const override;
    QStringList mimeTypes() const override;
    QMimeData *mimeData(const QModelIndexList &indexes) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    // Set the list of profile IDs, in the group's own order.
    void refreshTable(const QList<int> &ids = {}, bool mayNeedReset = false);

    // Invalidate one row so the view repaints (e.g. after latency/traffic update).
    void refreshProfileId(int profileId);

    void emplaceProfiles(int row1, int row2);

    int indexOfProfile(int id);

    // Vertical header label: "✓" for the running profile, else displayRow + 1.
    // A filter makes the two rows disagree, hence both arguments.
    QString rowLabel(int sourceRow, int displayRow) const;

    // Null if the profile could not be loaded; valid until the next model change.
    const FilterKey *filterKeyAt(int row) const;

    // Live facet lists computed from the current table for filter dropdowns.
    QStringList availableCountries() const;
    QList<QPair<QString, int>> availableSources() const;
    QList<QPair<QString, QString>> availableMarkerStages() const;

private:
    void ensureCached(int profileId) const;
    void evictOne() const;
    void setProfileIds(const QList<int> &ids);

    // Adds one row at the end without resetting the model. Only valid when the
    // group's list really did grow by that one id at the end.
    void appendProfileRow(int profileId);
    void ensureFilterIndex() const;

    // profile -> pool source, read once per table refresh. Two small hashes rather than a
    // per-row query: the source column is drawn for every visible row on every repaint.
    void ensurePoolIndex() const;
    [[nodiscard]] SourceEntry sourceEntryFor(int profileId, int gid) const;
    [[nodiscard]] QString sourceNameFor(int profileId, int gid) const;
    void populateFilterKey(const std::shared_ptr<Configs::Profile> &profile, FilterKey &key) const;

    QList<int> m_profileIds;
    mutable QHash<int, int> id2row;
    mutable QHash<int, std::shared_ptr<Configs::Profile>> m_cache;
    mutable QList<int> m_lruOrder;
    int m_cacheSize = 100;

    mutable QHash<int, FilterKey> m_filterKeys;
    mutable bool m_filterIndexBuilt = false;

    mutable QHash<int, int> m_profileToSource;
    mutable QHash<int, SourceEntry> m_sourceEntries;
    mutable QHash<int, SourceEntry> m_groupSourceEntries;
    mutable bool m_poolIndexBuilt = false;
};
