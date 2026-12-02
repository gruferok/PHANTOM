#include <include/database/entities/Group.h>

#include "include/database/GroupsRepo.h"
#include "include/database/PoolSourcesRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/PoolSource.h"
#include "include/global/Configs.hpp"
#include "include/testing/MarkerFilter.h"

#include <mutex>

namespace Configs
{
    void Group::clearCalculatedColumnWidth() {
        calculated_column_width.clear();
    }

    double bitrateToBps(const QString& str)
    {
        if (str.startsWith('-')) return 0.0;
        if (str.endsWith("Gbps", Qt::CaseInsensitive)) {
            double val = str.left(str.size() - 4).toDouble();
            return val * 1e9;
        }
        if (str.endsWith("Mbps", Qt::CaseInsensitive)) {
            double val = str.left(str.size() - 4).toDouble();
            return val * 1e6;
        }
        if (str.endsWith("Kbps", Qt::CaseInsensitive)) {
            double val = str.left(str.size() - 4).toDouble();
            return val * 1e3;
        }
        if (str == "N/A") return -1;
        return 0.0;
    }

    bool Group::SortProfiles(GroupSortAction sortAction) {
        if (!mutex.tryLock()) return false;
        std::unique_lock<QMutex> locker(mutex, std::adopt_lock);
        auto allProfs = dataManager->profilesRepo->GetProfileBatch(profiles); // to warm up the cache
        switch (sortAction.method) {
            case GroupSortMethod::Raw: {
                break;
            }
            case GroupSortMethod::ById: {
                break;
            }
            case GroupSortMethod::BySource: {
                QHash<int, std::shared_ptr<Profile>> byID;
                byID.reserve(allProfs.size());
                for (const auto& profile : allProfs) {
                    if (profile != nullptr) byID.insert(profile->id, profile);
                }
                const auto owners = dataManager->poolSourcesRepo != nullptr
                                        ? dataManager->poolSourcesRepo->Owners()
                                        : QHash<int, int>{};
                QHash<int, QString> sourceNames;
                if (dataManager->poolSourcesRepo != nullptr) {
                    for (const int sid : dataManager->poolSourcesRepo->GetAllSourceIds()) {
                        const auto src = dataManager->poolSourcesRepo->GetSource(sid);
                        if (src == nullptr) continue;
                        QString name = src->name.trimmed();
                        if (name.isEmpty() || name == QLatin1String("New source")) {
                            name = FormatDefaultSourceName(*src);
                        } else if (src->kind != SourceKind::Raw) {
                            const QString urlLabel = FormatDefaultSourceName(*src);
                            if (!urlLabel.isEmpty() && !name.contains(urlLabel, Qt::CaseInsensitive)) {
                                name += QStringLiteral(" · ") + urlLabel;
                            }
                        }
                        sourceNames.insert(sid, name);
                    }
                }
                const QString groupFallback = FormatSourceUrlLabel(url);
                QHash<int, QString> resolvedByProfile;
                resolvedByProfile.reserve(byID.size());
                for (auto it = byID.constBegin(); it != byID.constEnd(); ++it) {
                    const int sid = owners.value(it.key(), -1);
                    QString label = sid >= 0 ? sourceNames.value(sid) : QString();
                    if (label.isEmpty()) label = groupFallback;
                    resolvedByProfile.insert(it.key(), label);
                }
                std::ranges::stable_sort(profiles, [&](const int a, const int b) {
                    const QString& sa = resolvedByProfile[a];
                    const QString& sb = resolvedByProfile[b];
                    const bool aEmpty = sa.isEmpty();
                    const bool bEmpty = sb.isEmpty();
                    if (aEmpty != bEmpty) return !aEmpty;
                    const int cmp = sa.localeAwareCompare(sb);
                    if (cmp == 0) return false;
                    return sortAction.descending ? cmp > 0 : cmp < 0;
                });
                break;
            }
            case GroupSortMethod::ByCountry: {
                QHash<int, std::shared_ptr<Profile>> byID;
                byID.reserve(allProfs.size());
                for (const auto& profile : allProfs) {
                    if (profile != nullptr) byID.insert(profile->id, profile);
                }
                std::ranges::stable_sort(profiles, [&](const int a, const int b) {
                    const auto profA = byID.value(a);
                    const auto profB = byID.value(b);
                    const QString ca = profA ? profA->test_country.trimmed().toUpper() : QString();
                    const QString cb = profB ? profB->test_country.trimmed().toUpper() : QString();
                    const bool aEmpty = ca.isEmpty();
                    const bool bEmpty = cb.isEmpty();
                    if (aEmpty != bEmpty) return !aEmpty;
                    const int cmp = ca.localeAwareCompare(cb);
                    if (cmp != 0) return sortAction.descending ? cmp > 0 : cmp < 0;
                    const int la = (profA && profA->latency > 0) ? profA->latency : 100000;
                    const int lb = (profB && profB->latency > 0) ? profB->latency : 100000;
                    return la < lb;
                });
                break;
            }
            case GroupSortMethod::ByTestMarker: {
                if (sortAction.marker_id.isEmpty()) break;
                QHash<int, std::shared_ptr<Profile>> byID;
                for (const auto& profile : allProfs) {
                    if (profile != nullptr) byID.insert(profile->id, profile);
                }
                if (sortAction.marker_id == QLatin1String(TestMarkerIDs::Compliance)) {
                    auto buildSnapshots = [](const std::shared_ptr<Profile>& p) {
                        std::vector<MarkerSnapshot> out;
                        if (p == nullptr) return out;
                        const auto markers = p->TestMarkers();
                        out.reserve(static_cast<std::size_t>(markers.size()));
                        for (auto it = markers.constBegin(); it != markers.constEnd(); ++it) {
                            MarkerSnapshot snap;
                            snap.stageId = it.key().toStdString();
                            snap.displayName = ProfileTestMarkerDisplayName(it.key()).toStdString();
                            snap.passed = it.value().passed;
                            snap.reason = it.value().reason.toStdString();
                            out.push_back(std::move(snap));
                        }
                        return out;
                    };
                    QHash<int, std::vector<MarkerSnapshot>> snapshotsByID;
                    snapshotsByID.reserve(byID.size());
                    for (auto it = byID.constBegin(); it != byID.constEnd(); ++it) {
                        snapshotsByID.insert(it.key(), buildSnapshots(it.value()));
                    }
                    const std::vector<MarkerSnapshot> emptyMarkers;
                    std::ranges::stable_sort(profiles, [&](const int a, const int b) {
                        const auto profA = byID.value(a);
                        const auto profB = byID.value(b);
                        const auto itA = snapshotsByID.constFind(a);
                        const auto itB = snapshotsByID.constFind(b);
                        const auto& markersA = itA != snapshotsByID.constEnd() ? itA.value() : emptyMarkers;
                        const auto& markersB = itB != snapshotsByID.constEnd() ? itB.value() : emptyMarkers;
                        return CompareCompliance(
                                   profA ? profA->latency : 0, profA ? profA->dl_bps : 0, markersA,
                                   profB ? profB->latency : 0, profB ? profB->dl_bps : 0, markersB,
                                   sortAction.descending) < 0;
                    });
                    break;
                }
                std::ranges::stable_sort(profiles, [&](const int a, const int b) {
                    const auto profA = byID.value(a);
                    const auto profB = byID.value(b);
                    ProfileTestMarker markerA;
                    ProfileTestMarker markerB;
                    const ProfileTestMarker* aPtr = nullptr;
                    const ProfileTestMarker* bPtr = nullptr;
                    if (profA != nullptr && profA->HasTestMarker(sortAction.marker_id)) {
                        markerA = profA->TestMarker(sortAction.marker_id);
                        aPtr = &markerA;
                    }
                    if (profB != nullptr && profB->HasTestMarker(sortAction.marker_id)) {
                        markerB = profB->TestMarker(sortAction.marker_id);
                        bPtr = &markerB;
                    }
                    return CompareProfileTestMarkers(aPtr, bPtr, sortAction.marker_id,
                                                     sortAction.descending) < 0;
                });
                break;
            }
            case GroupSortMethod::ByAddress:
            case GroupSortMethod::ByName:
            case GroupSortMethod::ByTestResult:
            case GroupSortMethod::ByTraffic:
            case GroupSortMethod::BySecurity:
            case GroupSortMethod::ByType: {
                auto get_latency_for_sort = [](const std::shared_ptr<Profile>& prof) {
                    auto i = prof->latency;
                    if (i == 0) i = 100000;
                    if (i < 0) i = 99999;
                    return i;
                };
                std::ranges::sort(profiles,
                                  [&](int a, int b) {
                                      auto profA = dataManager->profilesRepo->GetProfile(a);
                                      auto profB = dataManager->profilesRepo->GetProfile(b);
                                      QString ms_a;
                                      QString ms_b;
                                      if (sortAction.method == GroupSortMethod::ByType) {
                                          ms_a = profA->outbound->DisplayType();
                                          ms_b = profB->outbound->DisplayType();
                                      } else if (sortAction.method == GroupSortMethod::ByName) {
                                          ms_a = profA->outbound->name;
                                          ms_b = profB->outbound->name;
                                      } else if (sortAction.method == GroupSortMethod::ByAddress) {
                                          ms_a = profA->outbound->DisplayAddress();
                                          ms_b = profB->outbound->DisplayAddress();
                                      } else if (sortAction.method == GroupSortMethod::BySecurity) {
                                          auto secA = profA->outbound->GetSecurity();
                                          auto secB = profB->outbound->GetSecurity();
                                          if (secA.level != secB.level) {
                                              return sortAction.descending ? secA.level > secB.level
                                                                           : secA.level < secB.level;
                                          }
                                          ms_a = secA.transport + secA.label;
                                          ms_b = secB.transport + secB.label;
                                      } else if (sortAction.method == GroupSortMethod::ByTestResult) {
                                          if (test_sort_by == testBy::latency) {
                                              return sortAction.descending ? get_latency_for_sort(profA) > get_latency_for_sort(profB) : get_latency_for_sort(profA) < get_latency_for_sort(profB);
                                          }
                                          auto dlScore = [](const std::shared_ptr<Profile>& p) -> double {
                                              if (p == nullptr) return 0.0;
                                              if (p->dl_speed == QLatin1String("N/A")) return -1.0;
                                              if (!p->dl_speed.isEmpty() && !p->dl_speed.startsWith('-')) {
                                                  return bitrateToBps(p->dl_speed);
                                              }
                                              return p->dl_bps > 0 ? static_cast<double>(p->dl_bps) * 8.0 : 0.0;
                                          };
                                          auto ulScore = [](const std::shared_ptr<Profile>& p) -> double {
                                              if (p == nullptr) return 0.0;
                                              if (p->ul_speed == QLatin1String("N/A")) return -1.0;
                                              if (!p->ul_speed.isEmpty() && !p->ul_speed.startsWith('-')) {
                                                  return bitrateToBps(p->ul_speed);
                                              }
                                              return p->ul_bps > 0 ? static_cast<double>(p->ul_bps) * 8.0 : 0.0;
                                          };
                                          if (test_sort_by == testBy::dlSpeed) {
                                              return sortAction.descending ? dlScore(profA) > dlScore(profB) : dlScore(profA) < dlScore(profB);
                                          }
                                          if (test_sort_by == testBy::ulSpeed) {
                                              return sortAction.descending ? ulScore(profA) > ulScore(profB) : ulScore(profA) < ulScore(profB);
                                          }
                                          if (test_sort_by == testBy::ipOut) {
                                              return sortAction.descending ? profA->ip_out > profB->ip_out : profA->ip_out < profB->ip_out;
                                          }
                                      } else if (sortAction.method == GroupSortMethod::ByTraffic) {
                                          if (traffic_sort_by == trafficBy::total) {
                                              auto totalA = profA->traffic_downlink + profA->traffic_uplink;
                                              auto totalB = profB->traffic_downlink + profB->traffic_uplink;
                                              return sortAction.descending ? totalA > totalB  : totalA < totalB;
                                          }
                                          if (traffic_sort_by == trafficBy::dl) {
                                              return sortAction.descending ? profA->traffic_downlink > profB->traffic_downlink : profA->traffic_downlink < profB->traffic_downlink;
                                          }
                                          if (traffic_sort_by == trafficBy::ul) {
                                              return sortAction.descending ? profA->traffic_uplink > profB->traffic_uplink : profA->traffic_uplink < profB->traffic_uplink;
                                          }
                                      }
                                      return sortAction.descending ? ms_a > ms_b : ms_a < ms_b;
                                  });
                break;
            }
        }
        return true;
    }
}
