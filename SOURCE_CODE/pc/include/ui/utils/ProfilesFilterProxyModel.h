#pragma once

#include <QSortFilterProxyModel>
#include <QString>

class ProfilesTableModel;

// Filters the profiles table by the filter header and quick-filter bar. Hiding
// rows rather than resetting the source model keeps the selection, current row,
// scroll position and profile cache alive across a filter change.
class ProfilesFilterProxyModel : public QSortFilterProxyModel {
    Q_OBJECT

public:
    struct FilterState {
        QString searchQuery;
        QString type;
        QString address;
        QString name;
        QString testQuery;
        QString sourceQuery;
        QString markersQuery;
        QString countryQuery;
        QString complianceQuery;
        QString pingQuery;
        QString chainQuery;
        QString dlQuery;
        QString ulQuery;
        QString servicesQuery;

        bool isEmpty() const {
            return searchQuery.isEmpty() &&
                   type.isEmpty() && address.isEmpty() && name.isEmpty() &&
                   testQuery.isEmpty() && sourceQuery.isEmpty() && markersQuery.isEmpty() &&
                   countryQuery.isEmpty() && complianceQuery.isEmpty() && pingQuery.isEmpty() &&
                   chainQuery.isEmpty() && dlQuery.isEmpty() && ulQuery.isEmpty() &&
                   servicesQuery.isEmpty();
        }

        bool operator==(const FilterState &other) const = default;
    };

    explicit ProfilesFilterProxyModel(QObject *parent = nullptr);

    void setFilters(const FilterState &state);
    void setFilters(const QString &type, const QString &address, const QString &name,
                    const QString &testQuery, const QString &sourceQuery = {},
                    const QString &markersQuery = {});
    bool hasActiveFilter() const;

    ProfilesTableModel *profilesModel() const;

    // -1 when the row has no counterpart (filtered out, or out of range).
    int toSourceRow(int proxyRow) const;
    int toProxyRow(int sourceRow) const;

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    bool portMatches(int port, const QString &raw) const;

    FilterState m_state;
};
