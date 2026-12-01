#include "include/ui/utils/ProfilesTableModel.h"
#include "include/global/Configs.hpp"
#include "include/database/entities/Profile.h"
#include "include/configs/common/Outbound.h"
#include <QApplication>
#include <QDateTime>
#include <QMimeData>
#include <QPalette>
#include <QStringList>
#include <algorithm>

#include "include/database/GroupsRepo.h"
#include "include/database/PoolSourcesRepo.h"
#include "include/database/ProfilesRepo.h"

ProfilesTableModel::ProfilesTableModel(QObject *parent)
    : QAbstractTableModel(parent) {}

int ProfilesTableModel::rowCount(const QModelIndex &parent) const {
    if (parent.isValid()) return 0;
    return m_profileIds.size();
}

int ProfilesTableModel::columnCount(const QModelIndex &parent) const {
    if (parent.isValid()) return 0;
    return ColumnCount;
}

Qt::ItemFlags ProfilesTableModel::flags(const QModelIndex &index) const {
    Qt::ItemFlags defaultFlags = QAbstractTableModel::flags(index);
    if (index.isValid()) {
        return Qt::ItemIsDragEnabled | defaultFlags;
    }
    return Qt::ItemIsDropEnabled | defaultFlags;
}

Qt::DropActions ProfilesTableModel::supportedDropActions() const {
    return Qt::MoveAction;
}

QStringList ProfilesTableModel::mimeTypes() const {
    return {"application/profile-row-number"};
}

QMimeData* ProfilesTableModel::mimeData(const QModelIndexList &indexes) const {
    auto *mimeData = new QMimeData;
    QByteArray encodedData;

    QDataStream stream(&encodedData, QIODevice::WriteOnly);

    if (!indexes.isEmpty()) {
        stream << indexes.at(0).row();
    }

    mimeData->setData("application/profile-row-number", encodedData);
    return mimeData;
}

void ProfilesTableModel::ensureCached(int profileId) const {
    if (m_cache.contains(profileId)) {
        for (int i = 0; i < m_lruOrder.size(); ++i) {
            if (m_lruOrder[i] == profileId) {
                m_lruOrder.move(i, m_lruOrder.size() - 1);
                break;
            }
        }
        return;
    }

    auto profile = Configs::dataManager->profilesRepo->GetProfile(profileId);
    if (!profile) return;

    while (m_cache.size() >= m_cacheSize && !m_lruOrder.isEmpty()) {
        evictOne();
    }
    m_cache[profileId] = profile;
    m_lruOrder.append(profileId);
}

void ProfilesTableModel::evictOne() const {
    if (m_lruOrder.isEmpty()) return;
    int id = m_lruOrder.takeFirst();
    m_cache.remove(id);
}

QVariant ProfilesTableModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_profileIds.size()
        || index.column() < 0 || index.column() >= ColumnCount) {
        return {};
    }
    const int profileId = m_profileIds[index.row()];
    if (role == ProfileIdRole) {
        return profileId;
    }
    ensureCached(profileId);
    auto it = m_cache.constFind(profileId);
    if (it == m_cache.constEnd()) return {};
    const std::shared_ptr<Configs::Profile> &profile = it.value();
    if (!profile) return {};

    const int startedId = Configs::dataManager->settingsRepo->started_id;
    const bool isRunning = (profile->id == startedId);
    QColor linkColor = isRunning ? QApplication::palette().link().color() : QColor();

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case ColType: {
            if (!profile->outbound) return QString();
            auto type = profile->outbound->DisplayType();
            if (Configs::dataManager->settingsRepo->show_config_security) {
                auto sec = profile->outbound->DisplaySecurity();
                if (!sec.isEmpty()) type += QStringLiteral(" (%1)").arg(sec);
            }
            return type;
        }
        case ColAddress: return profile->outbound ? profile->outbound->DisplayAddress() : QString();
        case ColName: return profile->outbound ? profile->outbound->name : QString();
        case ColTestResult: return profile->DisplayTestResult();
        case ColTraffic: return profile->DisplayTraffic();
        case ColSource: return sourceNameFor(profileId);
        case ColTestMarkers: return profile->DisplayTestMarkers();
        default: return {};
        }
    }
    if (role == Qt::ToolTipRole) {
        if (index.column() == ColType && Configs::dataManager->settingsRepo->show_config_security
            && profile->outbound && profile->outbound->GetSecurity().isDangerous()) {
            return tr("This config's traffic is not properly protected.");
        }
        if (index.column() == ColTestMarkers) {
            const auto markers = profile->TestMarkers();
            auto stages = markers.keys();
            std::sort(stages.begin(), stages.end());
            QStringList lines;
            if (profile->latency > 0 || profile->dl_bps > 0 || profile->ul_bps > 0) {
                QString summary = profile->latency > 0
                                      ? tr("Latency: %1 ms").arg(profile->latency)
                                      : tr("Latency: —");
                if (profile->dl_bps > 0) summary += QStringLiteral(" · ↓%1/s").arg(ReadableSize(profile->dl_bps));
                if (profile->ul_bps > 0) summary += QStringLiteral(" · ↑%1/s").arg(ReadableSize(profile->ul_bps));
                lines.append(summary);
            }
            for (const auto& stage : stages) {
                const auto& marker = markers[stage];
                QString line = QStringLiteral("%1 %2")
                                   .arg(marker.passed ? QStringLiteral("✓") : QStringLiteral("✗"),
                                        Configs::ProfileTestMarkerDisplayName(stage));
                if (marker.latency_ms >= 0) line += QStringLiteral(" (%1 ms)").arg(marker.latency_ms);
                if (marker.dl_bps >= 0) line += QStringLiteral(" ↓%1/s").arg(ReadableSize(marker.dl_bps));
                if (marker.ul_bps >= 0) line += QStringLiteral(" ↑%1/s").arg(ReadableSize(marker.ul_bps));
                if (!marker.reason.isEmpty()) line += QStringLiteral(" — %1").arg(marker.reason);
                if (marker.measured_at > 0) {
                    line += QStringLiteral("\n%1")
                                .arg(QDateTime::fromSecsSinceEpoch(marker.measured_at).toString(Qt::ISODate));
                }
                lines.append(line);
            }
            return lines.join(QStringLiteral("\n\n"));
        }
        return {};
    }
    if (role == Qt::ForegroundRole) {
        if (index.column() == ColTestResult) {
            QColor latencyColor = profile->DisplayLatencyColor();
            if (latencyColor.isValid()) return latencyColor;
        }
        if (isRunning && linkColor.isValid()) return linkColor;
        return {};
    }
    return {};
}

QVariant ProfilesTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role != Qt::DisplayRole) return {};
    if (orientation == Qt::Horizontal) {
        switch (section) {
        case ColType: return tr("Type");
        case ColAddress: return tr("Address");
        case ColName: return tr("Name");
        case ColTestResult: return tr("Test Result");
        case ColTraffic: return tr("Traffic");
        case ColSource: return tr("Source");
        case ColTestMarkers: return tr("Test markers");
        default: return {};
        }
    }
    return {};
}

void ProfilesTableModel::ensurePoolIndex() const {
    if (m_poolIndexBuilt) return;
    m_poolIndexBuilt = true;
    m_profileToSource = Configs::dataManager->poolSourcesRepo->Owners();
    m_sourceNames.clear();
    for (const int sourceId : Configs::dataManager->poolSourcesRepo->GetAllSourceIds()) {
        const auto source = Configs::dataManager->poolSourcesRepo->GetSource(sourceId);
        if (source != nullptr) {
            QString name = source->name.trimmed();
            if (name.isEmpty()) name = Configs::FormatDefaultSourceName(*source);
            m_sourceNames.insert(sourceId, name);
        }
    }
}

QString ProfilesTableModel::sourceNameFor(int profileId) const {
    ensurePoolIndex();
    auto ownerIt = m_profileToSource.constFind(profileId);
    if (ownerIt == m_profileToSource.constEnd()) {
        const int sourceId = Configs::dataManager->poolSourcesRepo->GetOwner(profileId);
        ownerIt = m_profileToSource.insert(profileId, sourceId);
    }
    if (ownerIt.value() < 0) return {};

    const int sourceId = ownerIt.value();
    auto nameIt = m_sourceNames.constFind(sourceId);
    if (nameIt == m_sourceNames.constEnd()) {
        const auto source = Configs::dataManager->poolSourcesRepo->GetSource(sourceId);
        if (source != nullptr) {
            QString name = source->name.trimmed();
            if (name.isEmpty()) name = Configs::FormatDefaultSourceName(*source);
            nameIt = m_sourceNames.insert(sourceId, name);
            return name;
        }
        return tr("source %1").arg(sourceId);
    }
    return nameIt.value();
}

void ProfilesTableModel::setProfileIds(const QList<int> &ids) {
    beginResetModel();
    m_profileIds = ids;
    id2row.clear();
    int idx=0;
    for (const auto &id : ids) {
        id2row.insert(id, idx++);
    }
    m_cache.clear();
    m_lruOrder.clear();
    m_filterKeys.clear();
    m_filterIndexBuilt = false;
    // A refresh follows every pool run, which is exactly when ownership changed.
    m_poolIndexBuilt = false;
    endResetModel();
}

namespace {
    ProfilesTableModel::FilterKey makeFilterKey(const std::shared_ptr<Configs::Profile> &profile) {
        ProfilesTableModel::FilterKey key;
        key.type = profile->type;
        key.country = profile->test_country;
        key.displayTestResult = profile->DisplayTestResult();
        key.latency = profile->latency;
        key.dlBps = profile->dl_bps;
        key.ulBps = profile->ul_bps;
        const auto markers = profile->TestMarkers();
        key.markers.reserve(static_cast<std::size_t>(markers.size()));
        for (auto it = markers.constBegin(); it != markers.constEnd(); ++it) {
            Configs::MarkerSnapshot snap;
            snap.stageId = it.key().toStdString();
            snap.displayName = Configs::ProfileTestMarkerDisplayName(it.key()).toStdString();
            snap.passed = it.value().passed;
            snap.reason = it.value().reason.toStdString();
            key.markers.push_back(std::move(snap));
        }
        if (profile->outbound) {
            key.address = profile->outbound->server;
            key.name = profile->outbound->name;
            key.port = profile->outbound->server_port;
        }
        return key;
    }
}

void ProfilesTableModel::ensureFilterIndex() const {
    if (m_filterIndexBuilt) return;
    m_filterIndexBuilt = true;
    m_filterKeys.clear();
    m_filterKeys.reserve(m_profileIds.size());
    for (const auto &profile : Configs::dataManager->profilesRepo->GetProfileBatch(m_profileIds)) {
        if (profile) m_filterKeys.insert(profile->id, makeFilterKey(profile));
    }
}

const ProfilesTableModel::FilterKey *ProfilesTableModel::filterKeyAt(int row) const {
    if (row < 0 || row >= m_profileIds.size()) return nullptr;
    ensureFilterIndex();
    auto it = m_filterKeys.constFind(m_profileIds[row]);
    return it == m_filterKeys.constEnd() ? nullptr : &it.value();
}

void ProfilesTableModel::refreshTable(const QList<int> &ids, bool mayNeedReset) {
    if (m_profileIds.isEmpty() && ids.isEmpty()) return;

    // One profile appended at the end - which is what saving a new one does,
    // since Group::AddProfile appends - does not need the model thrown away. A
    // reset drops the LRU cache and every filter key and makes the view rebuild
    // from nothing; in the pool group that is six figures of rows redone to show
    // one new line, and it is the suspect for the save that left the window
    // unresponsive for minutes.
    if (mayNeedReset && ids.length() == m_profileIds.length() + 1 &&
        std::equal(m_profileIds.cbegin(), m_profileIds.cend(), ids.cbegin())) {
        appendProfileRow(ids.last());
        return;
    }

    bool needFullReset = (ids.length() != m_profileIds.length()) && mayNeedReset;
    if (!needFullReset && !ids.isEmpty() && mayNeedReset) {
        for (int i=0; i < ids.length(); i++) {
            if (ids[i] != m_profileIds[i]) {
                needFullReset = true;
                break;
            }
        }
    }

    if (needFullReset) {
        setProfileIds(ids);
    } else {
        // A bulk refresh can rewrite filter fields (clearing tests wipes test_country)
        // and pool source ownerships.
        m_filterKeys.clear();
        m_filterIndexBuilt = false;
        m_poolIndexBuilt = false;

        QModelIndex topLeft = index(0, 0);
        QModelIndex bottomRight = index(m_profileIds.count() - 1, columnCount() - 1);

        emit dataChanged(topLeft, bottomRight);
    }
}

void ProfilesTableModel::appendProfileRow(int profileId) {
    const int row = static_cast<int>(m_profileIds.size());
    beginInsertRows(QModelIndex(), row, row);
    m_profileIds.append(profileId);
    id2row.insert(profileId, row);
    // Only the one new key: the index is a whole-group read, and rebuilding it
    // here would cost exactly what the reset above was avoiding. A profile that
    // cannot be loaded leaves the index incomplete, so that one is thrown away
    // and rebuilt on the next filter instead.
    if (m_filterIndexBuilt) {
        if (const auto profile = Configs::dataManager->profilesRepo->GetProfile(profileId)) {
            m_filterKeys.insert(profileId, makeFilterKey(profile));
        } else {
            m_filterKeys.clear();
            m_filterIndexBuilt = false;
        }
    }
    // The pool index is left alone on purpose: a profile the pool owns arrives
    // through a pool run, which refreshes the whole group anyway.
    endInsertRows();
}

void ProfilesTableModel::refreshProfileId(int profileId) {
    if (!id2row.contains(profileId)) return;
    // Keep the filter key in step before dataChanged makes the proxy re-test the row.
    if (m_filterIndexBuilt) {
        if (auto profile = Configs::dataManager->profilesRepo->GetProfile(profileId)) {
            m_filterKeys.insert(profileId, makeFilterKey(profile));
        }
    }
    auto r = id2row.value(profileId);
    QModelIndex top = index(r, 0);
    QModelIndex bottom = index(r, columnCount() - 1);
    emit dataChanged(top, bottom);
}

void ProfilesTableModel::emplaceProfiles(int row1, int row2) {
    if (m_profileIds.size() <= row1 || m_profileIds.size() <= row2) return;
    m_profileIds.insert(row2+1, m_profileIds[row1]);
    if (row1 < row2) m_profileIds.remove(row1);
    else m_profileIds.remove(row1+1);

    // Every row between the two shifted by one; id2row has to follow.
    const int from = std::max(std::min(row1, row2), 0);
    const int to = std::min(std::max(row1, row2), static_cast<int>(m_profileIds.size()) - 1);
    for (int i = from; i <= to; ++i) id2row[m_profileIds[i]] = i;
    for (int i = from; i <= to; ++i) refreshProfileId(m_profileIds[i]);
}

int ProfilesTableModel::indexOfProfile(int id) {
    if (id2row.contains(id)) return id2row.value(id);
    return -1;
}

QString ProfilesTableModel::rowLabel(int sourceRow, int displayRow) const {
    if (sourceRow < 0 || sourceRow >= m_profileIds.size()) return {};
    int id = m_profileIds[sourceRow];
    if (Configs::dataManager->settingsRepo->started_id == id) {
        return QStringLiteral("✓");
    }
    return QString::number(displayRow + 1) + QStringLiteral("  ");
}
