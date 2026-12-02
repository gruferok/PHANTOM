#include "include/ui/utils/ProfilesTableModel.h"
#include "include/global/Configs.hpp"
#include "include/global/CountryHelper.hpp"
#include "include/database/entities/Profile.h"
#include "include/configs/common/Outbound.h"
#include <QApplication>
#include <QDateTime>
#include <QMimeData>
#include <QPalette>
#include <QStringList>
#include <algorithm>

#include "include/database/GroupsRepo.h"
#include "include/database/entities/Group.h"
#include "include/database/entities/PoolSource.h"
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
        case ColSource: return sourceNameFor(profileId, profile->gid);
        case ColTestMarkers: {
            const auto markers = profile->TestMarkers();
            if (!markers.isEmpty()) return profile->DisplayTestMarkers();
            const qint64 cleanDl = profile->dl_speed.startsWith('-') ? 0 : profile->dl_bps;
            const qint64 cleanUl = profile->ul_speed.startsWith('-') ? 0 : profile->ul_bps;
            const bool hasSpeed = cleanDl > 0 || cleanUl > 0;
            const bool speedFailed =
                profile->dl_speed == QLatin1String("N/A") || profile->ul_speed == QLatin1String("N/A");
            if (profile->latency > 0) {
                if (hasSpeed) return tr("✓ Ping %1 ms · ✓ Speed").arg(profile->latency);
                if (speedFailed) return tr("✓ Ping %1 ms · ✗ Speed").arg(profile->latency);
                return tr("✓ Ping %1 ms · — Speed").arg(profile->latency);
            }
            if (profile->latency < 0) return tr("✗ Failed");
            if (hasSpeed) return tr("✓ Speed");
            if (speedFailed) return tr("✗ Speed");
            return tr("Not tested");
        }
        case ColCountry: {
            const QString code = profile->test_country.trimmed().toUpper();
            if (code.isEmpty()) return QStringLiteral("—");
            const QString flag = CountryCodeToFlag(code);
            return flag.isEmpty() ? code : (UNICODE_LRO + flag + QLatin1Char(' ') + code);
        }
        case ColCompliance: {
            const auto markers = profile->TestMarkers();
            if (!markers.isEmpty()) {
                int passedCount = 0;
                for (auto mit = markers.constBegin(); mit != markers.constEnd(); ++mit) {
                    if (mit.value().passed) ++passedCount;
                }
                return QStringLiteral("%1/%2").arg(passedCount).arg(markers.size());
            }
            const qint64 cleanDl = profile->dl_speed.startsWith('-') ? 0 : profile->dl_bps;
            const qint64 cleanUl = profile->ul_speed.startsWith('-') ? 0 : profile->ul_bps;
            const bool speedFailed =
                profile->dl_speed == QLatin1String("N/A") || profile->ul_speed == QLatin1String("N/A");
            if (profile->latency > 0) return speedFailed ? QStringLiteral("1/2") : QStringLiteral("✓");
            if (profile->latency < 0 || speedFailed) return QStringLiteral("✗");
            if (cleanDl > 0 || cleanUl > 0) return QStringLiteral("✓");
            return QStringLiteral("—");
        }
        case ColPing: {
            const QString dpId = QLatin1String(Configs::TestMarkerIDs::DirectPing);
            if (profile->HasTestMarker(dpId)) {
                const auto m = profile->TestMarker(dpId);
                if (m.passed && m.latency_ms >= 0) return tr("%1 ms").arg(m.latency_ms);
                if (m.passed) return QStringLiteral("✓");
                return QStringLiteral("✗");
            }
            if (profile->latency > 0) return tr("%1 ms").arg(profile->latency);
            if (profile->latency < 0) return QStringLiteral("✗");
            return QStringLiteral("—");
        }
        case ColChain: {
            const QString cpId = QLatin1String(Configs::TestMarkerIDs::ChainPing);
            if (!profile->HasTestMarker(cpId)) return QStringLiteral("—");
            const auto m = profile->TestMarker(cpId);
            if (m.passed) {
                return m.latency_ms >= 0 ? tr("✓ %1 ms").arg(m.latency_ms) : tr("✓ OK");
            }
            return QStringLiteral("✗");
        }
        case ColDownload: {
            if (!profile->dl_speed.isEmpty() && profile->dl_speed != QLatin1String("N/A") &&
                !profile->dl_speed.startsWith('-')) {
                return profile->dl_speed;
            }
            if (profile->dl_bps > 0) return ReadableSize(profile->dl_bps) + QStringLiteral("/s");
            for (const auto *id : {Configs::TestMarkerIDs::MinSpeed, Configs::TestMarkerIDs::ReferenceSpeed}) {
                const QString sid = QLatin1String(id);
                if (profile->HasTestMarker(sid)) {
                    const auto m = profile->TestMarker(sid);
                    if (m.dl_bps > 0) return ReadableSize(m.dl_bps) + QStringLiteral("/s");
                    if (!m.passed) return QStringLiteral("✗");
                }
            }
            if (profile->dl_speed == QLatin1String("N/A")) return QStringLiteral("✗");
            return QStringLiteral("—");
        }
        case ColUpload: {
            if (!profile->ul_speed.isEmpty() && profile->ul_speed != QLatin1String("N/A") &&
                !profile->ul_speed.startsWith('-')) {
                return profile->ul_speed;
            }
            if (profile->ul_bps > 0) return ReadableSize(profile->ul_bps) + QStringLiteral("/s");
            for (const auto *id : {Configs::TestMarkerIDs::MinSpeed, Configs::TestMarkerIDs::ReferenceSpeed}) {
                const QString sid = QLatin1String(id);
                if (profile->HasTestMarker(sid)) {
                    const auto m = profile->TestMarker(sid);
                    if (m.ul_bps > 0) return ReadableSize(m.ul_bps) + QStringLiteral("/s");
                    if (!m.passed && profile->ul_speed == QLatin1String("N/A")) return QStringLiteral("✗");
                }
            }
            if (profile->ul_speed == QLatin1String("N/A")) return QStringLiteral("✗");
            return QStringLiteral("—");
        }
        case ColServices: {
            const QString scId = QLatin1String(Configs::TestMarkerIDs::ServiceCheck);
            const QString wdId = QLatin1String(Configs::TestMarkerIDs::ServiceWatchdog);
            QList<Configs::ProfileTestMarker> svcMarkers;
            if (profile->HasTestMarker(scId)) svcMarkers.append(profile->TestMarker(scId));
            if (profile->HasTestMarker(wdId)) svcMarkers.append(profile->TestMarker(wdId));
            if (svcMarkers.isEmpty()) return QStringLiteral("—");
            bool anyFailed = false;
            QString failReason;
            for (const auto &m : svcMarkers) {
                if (!m.passed) {
                    anyFailed = true;
                    if (failReason.isEmpty()) failReason = m.reason.trimmed();
                }
            }
            if (!anyFailed) return tr("✓ OK");
            if (!failReason.isEmpty()) {
                const QString shortReason = failReason.size() > 20 ? failReason.left(18) + QStringLiteral("…") : failReason;
                return QStringLiteral("✗ ") + shortReason;
            }
            return tr("✗ Fail");
        }
        default: return {};
        }
    }

    if (role == Qt::TextAlignmentRole) {
        switch (index.column()) {
        case ColCountry:
        case ColCompliance:
        case ColPing:
        case ColChain:
        case ColDownload:
        case ColUpload:
            return static_cast<int>(Qt::AlignCenter);
        default:
            return {};
        }
    }

    if (role == Qt::ToolTipRole) {
        if (index.column() == ColType && Configs::dataManager->settingsRepo->show_config_security
            && profile->outbound && profile->outbound->GetSecurity().isDangerous()) {
            return tr("This config's traffic is not properly protected.");
        }
        if (index.column() == ColSource) {
            return sourceEntryFor(profileId, profile->gid).detail;
        }
        if (index.column() == ColCountry) {
            const QString code = profile->test_country.trimmed().toUpper();
            if (code.isEmpty() && profile->ip_out.isEmpty()) return {};
            QStringList parts;
            if (!code.isEmpty()) parts.append(tr("Country: %1").arg(code));
            if (!profile->ip_out.isEmpty()) parts.append(tr("Out IP: %1").arg(profile->ip_out));
            return parts.join(QLatin1Char('\n'));
        }
        if (index.column() == ColTestMarkers || index.column() == ColCompliance ||
            index.column() == ColPing || index.column() == ColChain ||
            index.column() == ColDownload || index.column() == ColUpload ||
            index.column() == ColServices) {
            const auto markers = profile->TestMarkers();
            auto stages = markers.keys();
            std::sort(stages.begin(), stages.end());
            QStringList lines;
            const qint64 cleanDl = profile->dl_speed.startsWith('-') ? 0 : profile->dl_bps;
            const qint64 cleanUl = profile->ul_speed.startsWith('-') ? 0 : profile->ul_bps;
            if (profile->latency != 0 || cleanDl > 0 || cleanUl > 0 || !profile->test_country.isEmpty()) {
                QString summary = profile->latency > 0
                                      ? tr("Latency: %1 ms").arg(profile->latency)
                                      : (profile->latency < 0 ? tr("Latency: failed") : tr("Latency: —"));
                if (cleanDl > 0) summary += QStringLiteral(" · ↓%1/s").arg(ReadableSize(cleanDl));
                if (cleanUl > 0) summary += QStringLiteral(" · ↑%1/s").arg(ReadableSize(cleanUl));
                if (!profile->test_country.isEmpty()) summary += QStringLiteral(" · %1").arg(profile->test_country);
                if (!profile->ip_out.isEmpty()) summary += QStringLiteral(" (%1)").arg(profile->ip_out);
                lines.append(summary);
            } else if (markers.isEmpty()) {
                lines.append(tr("Not tested yet. Run a URL, Speed, or Pipeline test to record outcomes."));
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
        if (index.column() == ColTestResult || index.column() == ColPing) {
            if (index.column() == ColPing && profile->HasTestMarker(QLatin1String(Configs::TestMarkerIDs::DirectPing))) {
                const auto m = profile->TestMarker(QLatin1String(Configs::TestMarkerIDs::DirectPing));
                if (!m.passed) return QColor(QStringLiteral("#d9534f"));
            }
            QColor latencyColor = profile->DisplayLatencyColor();
            if (latencyColor.isValid()) return latencyColor;
            if (index.column() == ColPing) return QColor(Qt::gray);
        }
        if (index.column() == ColTestMarkers || index.column() == ColCompliance) {
            const auto markers = profile->TestMarkers();
            if (!markers.isEmpty()) {
                int passedCount = 0;
                for (auto mit = markers.constBegin(); mit != markers.constEnd(); ++mit) {
                    if (mit.value().passed) ++passedCount;
                }
                if (passedCount == markers.size()) return QColor(QStringLiteral("#3ea86b"));
                if (passedCount > 0) return QColor(QStringLiteral("#d49b35"));
                return QColor(QStringLiteral("#d9534f"));
            }
            const qint64 cleanDl = profile->dl_speed.startsWith('-') ? 0 : profile->dl_bps;
            const qint64 cleanUl = profile->ul_speed.startsWith('-') ? 0 : profile->ul_bps;
            const bool speedFailed =
                profile->dl_speed == QLatin1String("N/A") || profile->ul_speed == QLatin1String("N/A");
            if (profile->latency > 0) {
                return speedFailed ? QColor(QStringLiteral("#d49b35")) : QColor(QStringLiteral("#3ea86b"));
            }
            if (profile->latency < 0 || speedFailed) return QColor(QStringLiteral("#d9534f"));
            if (cleanDl > 0 || cleanUl > 0) return QColor(QStringLiteral("#3ea86b"));
            return QColor(Qt::gray);
        }
        if (index.column() == ColChain) {
            const QString cpId = QLatin1String(Configs::TestMarkerIDs::ChainPing);
            if (!profile->HasTestMarker(cpId)) return QColor(Qt::gray);
            return profile->TestMarker(cpId).passed ? QColor(QStringLiteral("#3ea86b")) : QColor(QStringLiteral("#d9534f"));
        }
        if (index.column() == ColDownload) {
            if (profile->dl_speed == QLatin1String("N/A")) return QColor(QStringLiteral("#d9534f"));
            if ((!profile->dl_speed.isEmpty() && !profile->dl_speed.startsWith('-')) || profile->dl_bps > 0) {
                return QColor(QStringLiteral("#3ea86b"));
            }
            for (const auto *id : {Configs::TestMarkerIDs::MinSpeed, Configs::TestMarkerIDs::ReferenceSpeed}) {
                const QString sid = QLatin1String(id);
                if (profile->HasTestMarker(sid)) {
                    const auto m = profile->TestMarker(sid);
                    if (m.dl_bps > 0 && m.passed) return QColor(QStringLiteral("#3ea86b"));
                    if (!m.passed) return QColor(QStringLiteral("#d9534f"));
                }
            }
            return QColor(Qt::gray);
        }
        if (index.column() == ColUpload) {
            if (profile->ul_speed == QLatin1String("N/A")) return QColor(QStringLiteral("#d9534f"));
            if ((!profile->ul_speed.isEmpty() && !profile->ul_speed.startsWith('-')) || profile->ul_bps > 0) {
                return QColor(QStringLiteral("#3ea86b"));
            }
            for (const auto *id : {Configs::TestMarkerIDs::MinSpeed, Configs::TestMarkerIDs::ReferenceSpeed}) {
                const QString sid = QLatin1String(id);
                if (profile->HasTestMarker(sid)) {
                    const auto m = profile->TestMarker(sid);
                    if (m.ul_bps > 0 && m.passed) return QColor(QStringLiteral("#3ea86b"));
                }
            }
            return QColor(Qt::gray);
        }
        if (index.column() == ColServices) {
            const QString scId = QLatin1String(Configs::TestMarkerIDs::ServiceCheck);
            const QString wdId = QLatin1String(Configs::TestMarkerIDs::ServiceWatchdog);
            if (!profile->HasTestMarker(scId) && !profile->HasTestMarker(wdId)) return QColor(Qt::gray);
            const bool scOk = !profile->HasTestMarker(scId) || profile->TestMarker(scId).passed;
            const bool wdOk = !profile->HasTestMarker(wdId) || profile->TestMarker(wdId).passed;
            return (scOk && wdOk) ? QColor(QStringLiteral("#3ea86b")) : QColor(QStringLiteral("#d9534f"));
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
        case ColCountry: return tr("Country");
        case ColCompliance: return tr("Score");
        case ColPing: return tr("Ping");
        case ColChain: return tr("Chain");
        case ColDownload: return tr("DL");
        case ColUpload: return tr("UL");
        case ColServices: return tr("Services");
        default: return {};
        }
    }
    return {};
}

namespace {
    ProfilesTableModel::SourceEntry buildPoolSourceEntry(const std::shared_ptr<Configs::PoolSource> &source) {
        ProfilesTableModel::SourceEntry entry;
        if (source == nullptr) return entry;
        const QString defaultLabel = Configs::FormatDefaultSourceName(*source);
        QString name = source->name.trimmed();
        if (name.isEmpty() || name == QLatin1String("New source")) {
            name = defaultLabel;
        } else if (source->kind != Configs::SourceKind::Raw && !defaultLabel.isEmpty()
                   && !name.contains(defaultLabel, Qt::CaseInsensitive)) {
            name += QStringLiteral(" · ") + defaultLabel;
        }
        entry.name = name;
        QStringList detailParts;
        detailParts.append(name);
        if (source->kind == Configs::SourceKind::Repository) {
            detailParts.append(QObject::tr("Kind: GitHub repository"));
        } else if (source->kind == Configs::SourceKind::Subscription) {
            detailParts.append(QObject::tr("Kind: Subscription URL"));
        } else if (source->kind == Configs::SourceKind::UrlList) {
            detailParts.append(QObject::tr("Kind: URL list"));
        } else {
            detailParts.append(QObject::tr("Kind: Pasted links"));
        }
        const QString payload = source->payload.trimmed();
        if (!payload.isEmpty() && source->kind != Configs::SourceKind::Raw) {
            detailParts.append(payload.left(300));
        }
        entry.detail = detailParts.join(QLatin1Char('\n'));
        return entry;
    }

    ProfilesTableModel::SourceEntry buildGroupSourceEntry(const std::shared_ptr<Configs::Group> &group) {
        ProfilesTableModel::SourceEntry entry;
        if (group == nullptr) return entry;
        const QString url = group->url.trimmed();
        if (url.isEmpty()) return entry;
        entry.name = Configs::FormatSourceUrlLabel(url);
        entry.detail = QStringLiteral("%1\n%2")
                           .arg(QObject::tr("Group: %1").arg(group->name), url);
        return entry;
    }
} // namespace

void ProfilesTableModel::ensurePoolIndex() const {
    if (m_poolIndexBuilt) return;
    m_poolIndexBuilt = true;
    m_profileToSource = Configs::dataManager->poolSourcesRepo->Owners();
    m_sourceEntries.clear();
    for (const int sourceId : Configs::dataManager->poolSourcesRepo->GetAllSourceIds()) {
        const auto source = Configs::dataManager->poolSourcesRepo->GetSource(sourceId);
        if (source != nullptr) {
            m_sourceEntries.insert(sourceId, buildPoolSourceEntry(source));
        }
    }
    m_groupSourceEntries.clear();
    for (const int groupId : Configs::dataManager->groupsRepo->GetAllGroupIds()) {
        const auto group = Configs::dataManager->groupsRepo->GetGroup(groupId);
        if (group != nullptr && !group->url.trimmed().isEmpty()) {
            m_groupSourceEntries.insert(groupId, buildGroupSourceEntry(group));
        }
    }
}

ProfilesTableModel::SourceEntry ProfilesTableModel::sourceEntryFor(int profileId, int gid) const {
    ensurePoolIndex();
    auto ownerIt = m_profileToSource.constFind(profileId);
    if (ownerIt == m_profileToSource.constEnd()) {
        const int sourceId = Configs::dataManager->poolSourcesRepo->GetOwner(profileId);
        ownerIt = m_profileToSource.insert(profileId, sourceId);
    }
    const int sourceId = ownerIt.value();
    if (sourceId >= 0) {
        auto entryIt = m_sourceEntries.constFind(sourceId);
        if (entryIt == m_sourceEntries.constEnd()) {
            const auto source = Configs::dataManager->poolSourcesRepo->GetSource(sourceId);
            if (source != nullptr) {
                entryIt = m_sourceEntries.insert(sourceId, buildPoolSourceEntry(source));
                return entryIt.value();
            }
            const QString fallback = tr("source %1").arg(sourceId);
            return {fallback, fallback};
        }
        return entryIt.value();
    }
    auto grpIt = m_groupSourceEntries.constFind(gid);
    if (grpIt != m_groupSourceEntries.constEnd()) {
        return grpIt.value();
    }
    if (gid >= 0) {
        const auto group = Configs::dataManager->groupsRepo->GetGroup(gid);
        if (group != nullptr && !group->url.trimmed().isEmpty()) {
            const auto entry = buildGroupSourceEntry(group);
            m_groupSourceEntries.insert(gid, entry);
            return entry;
        }
    }
    return {};
}

QString ProfilesTableModel::sourceNameFor(int profileId, int gid) const {
    return sourceEntryFor(profileId, gid).name;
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

void ProfilesTableModel::populateFilterKey(const std::shared_ptr<Configs::Profile> &profile, FilterKey &key) const {
    key.type = profile->type;
    key.country = profile->test_country;
    key.displayTestResult = profile->DisplayTestResult();
    key.latency = profile->latency;
    key.dlBps = profile->dl_speed.startsWith('-') ? 0 : profile->dl_bps;
    key.ulBps = profile->ul_speed.startsWith('-') ? 0 : profile->ul_bps;
    if (key.latency == 0 && profile->HasTestMarker(QLatin1String(Configs::TestMarkerIDs::DirectPing))) {
        const auto dp = profile->TestMarker(QLatin1String(Configs::TestMarkerIDs::DirectPing));
        if (dp.passed && dp.latency_ms > 0) key.latency = static_cast<int>(dp.latency_ms);
        else if (!dp.passed) key.latency = -1;
    }
    for (const auto *id : {Configs::TestMarkerIDs::MinSpeed, Configs::TestMarkerIDs::ReferenceSpeed}) {
        const QString sid = QLatin1String(id);
        if (profile->HasTestMarker(sid)) {
            const auto sm = profile->TestMarker(sid);
            if (key.dlBps == 0 && sm.dl_bps > 0) key.dlBps = sm.dl_bps;
            if (key.ulBps == 0 && sm.ul_bps > 0) key.ulBps = sm.ul_bps;
        }
    }
    const auto src = sourceEntryFor(profile->id, profile->gid);
    key.source = src.name;
    key.sourceDetail = src.detail;
    const auto markers = profile->TestMarkers();
    key.markers.clear();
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
}

void ProfilesTableModel::ensureFilterIndex() const {
    if (m_filterIndexBuilt) return;
    m_filterIndexBuilt = true;
    m_filterKeys.clear();
    m_filterKeys.reserve(m_profileIds.size());
    ensurePoolIndex();
    for (const auto &profile : Configs::dataManager->profilesRepo->GetProfileBatch(m_profileIds)) {
        if (!profile) continue;
        FilterKey key;
        populateFilterKey(profile, key);
        m_filterKeys.insert(profile->id, std::move(key));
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
            FilterKey fk; populateFilterKey(profile, fk); m_filterKeys.insert(profileId, std::move(fk));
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
            FilterKey fk; populateFilterKey(profile, fk); m_filterKeys.insert(profileId, std::move(fk));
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


QStringList ProfilesTableModel::availableCountries() const {
    ensureFilterIndex();
    QHash<QString, int> counts;
    for (const int id : m_profileIds) {
        const auto it = m_filterKeys.constFind(id);
        if (it == m_filterKeys.constEnd()) continue;
        const QString code = it->country.trimmed().toUpper();
        if (!code.isEmpty()) counts[code] += 1;
    }
    QStringList list = counts.keys();
    std::sort(list.begin(), list.end(), [&](const QString &a, const QString &b) {
        if (counts[a] != counts[b]) return counts[a] > counts[b];
        return a < b;
    });
    return list;
}

QList<QPair<QString, int>> ProfilesTableModel::availableSources() const {
    ensureFilterIndex();
    QHash<QString, int> counts;
    for (const int id : m_profileIds) {
        const auto it = m_filterKeys.constFind(id);
        if (it == m_filterKeys.constEnd()) continue;
        if (!it->source.isEmpty()) counts[it->source] += 1;
    }
    QList<QPair<QString, int>> list;
    list.reserve(counts.size());
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
        list.append({it.key(), it.value()});
    }
    std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) {
        if (a.second != b.second) return a.second > b.second;
        return a.first.localeAwareCompare(b.first) < 0;
    });
    return list;
}

QList<QPair<QString, QString>> ProfilesTableModel::availableMarkerStages() const {
    ensureFilterIndex();
    QHash<QString, QString> stages;
    for (const int id : m_profileIds) {
        const auto it = m_filterKeys.constFind(id);
        if (it == m_filterKeys.constEnd()) continue;
        for (const auto &m : it->markers) {
            const QString sid = QString::fromStdString(m.stageId);
            if (!sid.isEmpty() && !stages.contains(sid)) {
                stages.insert(sid, QString::fromStdString(m.displayName));
            }
        }
    }
    QList<QPair<QString, QString>> list;
    list.reserve(stages.size());
    for (auto it = stages.constBegin(); it != stages.constEnd(); ++it) {
        list.append({it.key(), it.value()});
    }
    std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) {
        return a.second.localeAwareCompare(b.second) < 0;
    });
    return list;
}
