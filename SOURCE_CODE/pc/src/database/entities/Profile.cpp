#include <include/database/entities/Profile.h>

#include <QJsonDocument>
#include <QMutexLocker>
#include <QSet>
#include <QStringList>

#include <algorithm>

#include "include/database/GroupsRepo.h"
#include "include/global/Configs.hpp"

namespace Configs
{
    Profile::Profile(Configs::outbound *outbound, const QString &type_)
    {
        if (!type_.isEmpty()) this->type = type_;


        if (outbound != nullptr) {
            this->outbound = std::shared_ptr<Configs::outbound>(outbound);
        }
    }

    void Profile::ClearTestResults() {
        test_country.clear();
        ip_out.clear();
        latency = 0;
        latency_at = 0;
        dl_speed.clear();
        ul_speed.clear();
        // v2: pipeline speed floor - the numbers go with the strings they mirror,
        // or a cleared row would still carry a rate the speed stage would judge.
        dl_bps = 0;
        ul_bps = 0;
        // Persistent markers are cleared by ProfilesRepo::ClearTestMarkersBatch,
        // which publishes the in-memory clear only after its transaction commits.
    }

    QHash<QString, ProfileTestMarker> Profile::TestMarkers() const {
        QMutexLocker lock(&testMarkersMutex_);
        return testMarkers_;
    }

    ProfileTestMarker Profile::TestMarker(const QString& stageID) const {
        QMutexLocker lock(&testMarkersMutex_);
        return testMarkers_.value(stageID);
    }

    bool Profile::HasTestMarker(const QString& stageID) const {
        QMutexLocker lock(&testMarkersMutex_);
        return testMarkers_.contains(stageID);
    }

    void Profile::SetTestMarker(const ProfileTestMarker& marker) {
        if (marker.stage_id.isEmpty()) return;
        QMutexLocker lock(&testMarkersMutex_);
        testMarkers_.insert(marker.stage_id, marker);
    }

    void Profile::ClearTestMarkers() {
        QMutexLocker lock(&testMarkersMutex_);
        testMarkers_.clear();
    }

    QString Profile::DisplayTestMarkers() const {
        const auto markers = TestMarkers();
        if (markers.isEmpty()) return {};
        auto stages = markers.keys();
        std::sort(stages.begin(), stages.end());
        int passedCount = 0;
        QStringList parts;
        parts.reserve(stages.size());
        for (const auto& stage : stages) {
            const auto& marker = markers[stage];
            if (marker.passed) ++passedCount;
            QString part = QString(marker.passed ? QStringLiteral("✓ ") : QStringLiteral("✗ ")) +
                           ProfileTestMarkerDisplayName(stage);
            if (marker.latency_ms >= 0) part += QStringLiteral(" %1 ms").arg(marker.latency_ms);
            if (marker.dl_bps >= 0) part += QStringLiteral(" ↓%1/s").arg(ReadableSize(marker.dl_bps));
            if (marker.ul_bps >= 0) part += QStringLiteral(" ↑%1/s").arg(ReadableSize(marker.ul_bps));
            parts.append(part);
        }
        return QStringLiteral("[%1/%2] %3").arg(passedCount).arg(stages.size()).arg(parts.join(QStringLiteral(" · ")));
    }

    void Profile::SetLatency(int ms) {
        latency = ms;
        // 0 means "never measured", so an explicit reset must clear the stamp
        // rather than record the moment we forgot the result.
        latency_at = ms == 0 ? 0 : QDateTime::currentSecsSinceEpoch();
    }

    QString Profile::DisplayTestResult() const {
        auto group = dataManager->groupsRepo->GetGroup(gid);
        if (group == nullptr) return "";
        QString result;
        if (!test_country.isEmpty()) result += UNICODE_LRO + CountryCodeToFlag(test_country) + " ";
        if (latency < 0) {
            result = "Unavailable";
            return result;
        } else if (latency > 0) {
            result += QString("%1 ms").arg(latency);
        }
        bool showSpeed = group->test_items_to_show == testShowItems::all || group->test_items_to_show == testShowItems::speedOnly;
        bool showIP = group->test_items_to_show == testShowItems::all || group->test_items_to_show == testShowItems::ipOnly;
        if (!dl_speed.isEmpty() && dl_speed != "N/A" && !dl_speed.startsWith('-') && showSpeed) result += " ↓" + dl_speed;
        if (!ul_speed.isEmpty() && ul_speed != "N/A" && !ul_speed.startsWith('-') && showSpeed) result += " ↑" + ul_speed;
        if (!ip_out.isEmpty() && showIP) result += " 🌐" + ip_out;
        return result;
    }

    QColor Profile::DisplayLatencyColor() const {
        if (latency < 0) {
            return Qt::darkGray;
        } else if (latency > 0) {
            if (latency <= 100) {
                return Qt::darkGreen;
            } else if (latency <= 300)
            {
                return Qt::darkYellow;
            } else {
                return Qt::red;
            }
        } else {
            return {};
        }
    }

    QString Profile::DisplayTraffic() const {
        if (traffic_downlink + traffic_uplink == 0) return "";
        return UNICODE_LRO + QString("%1↑ %2↓").arg(ReadableSize(traffic_uplink), ReadableSize(traffic_downlink));
    }

    void Profile::ResetTraffic() {
        traffic_downlink = 0;
        traffic_uplink = 0;
    }

        QString ProfileFilter_ent_key(const std::shared_ptr<Configs::Profile> &ent, bool ignoreMetadata) {
        auto key = ent->outbound->ExportJsonLink(ignoreMetadata);
        return key;
    }

    QString ProfileFilter_ent_identity_key(const std::shared_ptr<Configs::Profile> &ent) {
        // v2: subscription blacklist - one implementation, reachable from
        // outside this file through ProfileFilter::IdentityKey. Two copies of
        // this rule would drift, and a blacklist keyed differently from the
        // refresh diff is a blacklist that stops matching.
        return ProfileFilter::IdentityKey(ent);
    }

    // v2: subscription blacklist
    QString ProfileFilter::IdentityKey(const std::shared_ptr<Configs::Profile> &ent) {
        if (ent == nullptr || ent->outbound == nullptr) return {};
        auto obj = ent->outbound->ExportIdentity();
        return ent->type + "|" + QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }

    void ProfileFilter::Uniq(const QList<std::shared_ptr<Profile>> &in,
                             QList<std::shared_ptr<Profile>> &out,
                             bool keep_last, bool ignoreMetadata) {
        QMap<QString, std::shared_ptr<Profile>> hashMap;

        for (const auto &ent: in) {
            QString key = ProfileFilter_ent_key(ent, ignoreMetadata);
            if (hashMap.contains(key)) {
                if (keep_last) {
                    out.removeAll(hashMap[key]);
                    hashMap[key] = ent;
                    out += ent;
                }
            } else {
                hashMap[key] = ent;
                out += ent;
            }
        }
    }

    void ProfileFilter::Common(const QList<std::shared_ptr<Profile>> &src,
                               const QList<std::shared_ptr<Profile>> &dst,
                               QList<std::shared_ptr<Profile>> &outSrc,
                               QList<std::shared_ptr<Profile>> &outDst,
                               bool ignoreMetadata) {
        QMap<QString, std::shared_ptr<Profile>> hashMap;

        for (const auto &ent: src) {
            QString key = ProfileFilter_ent_key(ent, ignoreMetadata);
            hashMap[key] = ent;
        }
        for (const auto &ent: dst) {
            QString key = ProfileFilter_ent_key(ent, ignoreMetadata);
            if (hashMap.contains(key)) {
                outDst += ent;
                outSrc += hashMap[key];
            }
        }
    }

    void ProfileFilter::OnlyInSrc(const QList<std::shared_ptr<Profile>> &src,
                                  const QList<std::shared_ptr<Profile>> &dst,
                                  QList<std::shared_ptr<Profile>> &out,
                                  bool ignoreMetadata) {
        QMap<QString, bool> hashMap;

        for (const auto &ent: dst) {
            QString key = ProfileFilter_ent_key(ent, ignoreMetadata);
            hashMap[key] = true;
        }
        for (const auto &ent: src) {
            QString key = ProfileFilter_ent_key(ent, ignoreMetadata);
            if (!hashMap.contains(key)) out += ent;
        }
    }

    void ProfileFilter::OnlyInSrc_ByPointer(const QList<std::shared_ptr<Profile>> &src,
                                            const QList<std::shared_ptr<Profile>> &dst,
                                            QList<std::shared_ptr<Profile>> &out) {
        for (const auto &ent: src) {
            if (!dst.contains(ent)) out += ent;
        }
    }

    void ProfileFilter::ChangedByIdentity(QList<std::shared_ptr<Profile>> &src,
                                          QList<std::shared_ptr<Profile>> &dst,
                                          QList<std::shared_ptr<Profile>> &changedSrc,
                                          QList<std::shared_ptr<Profile>> &changedDst) {
        QMap<QString, QList<std::shared_ptr<Profile>>> srcByKey;
        for (const auto &ent: src) {
            srcByKey[ProfileFilter_ent_identity_key(ent)].append(ent);
        }

        QSet<Profile *> matchedSrc;
        QList<std::shared_ptr<Profile>> remainingDst;
        for (const auto &ent: dst) {
            auto &bucket = srcByKey[ProfileFilter_ent_identity_key(ent)];
            if (bucket.isEmpty()) {
                remainingDst += ent;
                continue;
            }
            auto srcEnt = bucket.takeFirst();
            changedSrc += srcEnt;
            changedDst += ent;
            matchedSrc.insert(srcEnt.get());
        }

        QList<std::shared_ptr<Profile>> remainingSrc;
        for (const auto &ent: src) {
            if (!matchedSrc.contains(ent.get())) remainingSrc += ent;
        }
        src = remainingSrc;
        dst = remainingDst;
    }
}
