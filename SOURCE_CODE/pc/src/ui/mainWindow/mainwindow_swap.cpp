// v2: hot swap — replacing the running profile without restarting the core.
// docs/superpowers/specs/2026-09-14-hot-swap-design.md, 3.4 (and 3.6 for the
// phase-B rule replacement).
//
// The running sing-box instance holds a handful of stable `phantom-slot`
// outbounds (`proxy`, `warp-bypass`, `rslot-<k>`, `<chain>-tail`). Everything
// else carries an `@<generation>` suffix. Switching a profile therefore means:
// create the next generation's outbounds inside the live instance, point the
// slots at them, and drop the old generation. Nothing else in the config moves,
// so the Tun adapter, its routes and every connection that does not go through a
// retargeted slot survive untouched.

#include "include/ui/mainwindow.h"

#include "include/api/RPC.h"
#include "include/configs/common/xrayStreamSetting.h"
#include "include/configs/generate.h"
#include "include/configs/zapret/ZapretManager.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/global/Logger.hpp"
#include "include/stats/autoselector/AutoSelectorMonitor.hpp"
#include "include/stats/traffic/TrafficLooper.hpp"

#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QMutexLocker>
#include <QSet>

#include <algorithm>

using namespace API;

namespace {
    // Canonical text of one top-level section. QJsonObject sorts its keys, so this
    // is stable for objects; arrays keep their order, which is exactly what has to
    // match (rule order is semantics).
    QString sectionJson(const QJsonObject &config, const QString &key) {
        const auto value = config.value(key);
        if (value.isArray()) return QString::fromUtf8(QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact));
        if (value.isObject()) return QString::fromUtf8(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact));
        if (value.isUndefined()) return QStringLiteral("<absent>");
        return QString::fromUtf8(QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact));
    }

    QString arrayJson(const QJsonArray &arr) {
        return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    }

    // The same object without its `rules` array: what phase B may leave alone.
    QString withoutRules(const QJsonObject &config, const QString &key) {
        auto obj = config.value(key).toObject();
        obj.remove("rules");
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }

    QStringList slotNames(const std::shared_ptr<Configs::BuildConfigResult> &build) {
        QStringList names;
        for (const auto &slot : build->slotTargets) names << slot.slot;
        names.sort();
        return names;
    }

    // ------------------------------------------------ "did anything change?"
    //
    // Two builds of the same profile under the same settings differ in exactly
    // two places by construction: the generation suffix on every tag, and the
    // port and credentials of the loopback bridges into a fresh Xray instance.
    // Everything below strips those so the rest can be compared byte for byte.

    QString withoutGeneration(const QString &tag) {
        const int at = tag.lastIndexOf(QLatin1Char('@'));
        if (at <= 0) return tag;
        for (int i = at + 1; i < tag.size(); ++i) {
            if (!tag.at(i).isDigit()) return tag;
        }
        return at + 1 < tag.size() ? tag.left(at) : tag;
    }

    QJsonValue normalisedForCompare(const QJsonValue &value, const QSet<QString> &volatileTags);

    QJsonObject normalisedObject(const QJsonObject &object, const QSet<QString> &volatileTags) {
        static const QSet<QString> tagKeys = {QStringLiteral("tag"), QStringLiteral("detour"),
                                              QStringLiteral("target"), QStringLiteral("outbound")};
        QJsonObject out;
        for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
            const auto &key = it.key();
            const auto &v = it.value();
            if (v.isString() && tagKeys.contains(key)) {
                out.insert(key, withoutGeneration(v.toString()));
            } else if (v.isArray() && key == QStringLiteral("outbounds")) {
                // A selector group's member list, or a nested config's outbounds.
                QJsonArray arr;
                for (const auto &member : v.toArray()) {
                    arr.append(member.isString() ? QJsonValue(withoutGeneration(member.toString()))
                                                 : normalisedForCompare(member, volatileTags));
                }
                out.insert(key, arr);
            } else {
                out.insert(key, normalisedForCompare(v, volatileTags));
            }
        }
        // A bridge outbound: the loopback port and the random password are new
        // every build (see BuildConfigResult::volatileBridgeTags).
        if (volatileTags.contains(out.value(QStringLiteral("tag")).toString())) {
            out.remove(QStringLiteral("server_port"));
            out.remove(QStringLiteral("username"));
            out.remove(QStringLiteral("password"));
        }
        return out;
    }

    QJsonValue normalisedForCompare(const QJsonValue &value, const QSet<QString> &volatileTags) {
        if (value.isObject()) return normalisedObject(value.toObject(), volatileTags);
        if (value.isArray()) {
            QJsonArray arr;
            for (const auto &item : value.toArray()) arr.append(normalisedForCompare(item, volatileTags));
            return arr;
        }
        return value;
    }

    // The Xray side: the generator's bridge inbounds (`<tag>-inbound` for a chain
    // hop, `throne-bridge` in front of a custom full config) carry the same fresh
    // port and password. Everything else in the Xray config is compared as is.
    QJsonObject normalisedXray(QJsonObject config) {
        auto inbounds = config.value(QStringLiteral("inbounds")).toArray();
        for (qsizetype i = 0; i < inbounds.size(); ++i) {
            auto inbound = inbounds.at(i).toObject();
            const auto tag = inbound.value(QStringLiteral("tag")).toString();
            if (tag.endsWith(QStringLiteral("-inbound")) || tag == QStringLiteral("throne-bridge")) {
                inbound.remove(QStringLiteral("port"));
                inbound.remove(QStringLiteral("settings"));
                inbounds[i] = inbound;
            }
        }
        config.insert(QStringLiteral("inbounds"), inbounds);
        return config;
    }

    // Everything a swap would send, less what legitimately differs between two
    // builds of the same thing. Equal fingerprints mean the swap has nothing to
    // do: the running generation already is this profile in this configuration.
    QString swapFingerprint(const std::shared_ptr<Configs::BuildConfigResult> &build) {
        QSet<QString> volatileTags;
        for (const auto &tag : build->volatileBridgeTags) volatileTags.insert(withoutGeneration(tag));

        QJsonObject fp;
        QJsonArray outbounds;
        for (const auto &json : build->genOutbounds) {
            outbounds.append(normalisedForCompare(QJsonDocument::fromJson(json.toUtf8()).object(), volatileTags));
        }
        fp.insert(QStringLiteral("outbounds"), outbounds);
        QJsonArray endpoints;
        for (const auto &json : build->genEndpoints) {
            endpoints.append(normalisedForCompare(QJsonDocument::fromJson(json.toUtf8()).object(), volatileTags));
        }
        fp.insert(QStringLiteral("endpoints"), endpoints);
        QJsonArray slotArr;
        for (const auto &slot : build->slotTargets) {
            slotArr.append(QJsonObject{{QStringLiteral("slot"), slot.slot},
                                     {QStringLiteral("target"), withoutGeneration(slot.target)}});
        }
        fp.insert(QStringLiteral("slots"), slotArr);
        fp.insert(QStringLiteral("xray"), normalisedXray(build->xrayConfig));
        QJsonArray fulls;
        for (const auto &json : build->xrayFullConfigs) {
            fulls.append(normalisedXray(QJsonDocument::fromJson(json.toUtf8()).object()));
        }
        fp.insert(QStringLiteral("xray_full"), fulls);
        fp.insert(QStringLiteral("direct_domains"), QJsonArray::fromStringList(build->directDomains));
        fp.insert(QStringLiteral("xray_dns_strategy"), build->xrayOutboundDnsStrategy);
        fp.insert(QStringLiteral("xray_lazy_start"), build->xrayLazyStart);
        fp.insert(QStringLiteral("xray_idle_seconds"), build->xrayIdleSeconds);
        fp.insert(QStringLiteral("xray_full_idle_seconds"), build->xrayFullIdleSeconds);
        return QString::fromUtf8(QJsonDocument(fp).toJson(QJsonDocument::Compact));
    }
} // namespace

// ---------------------------------------------------------------- eligibility

SwapPlan MainWindow::SwapEligibility(const std::shared_ptr<Configs::BuildConfigResult> &previous,
                                     const std::shared_ptr<Configs::BuildConfigResult> &next) const {
    SwapPlan plan;
    auto reject = [&plan](const QString &what) {
        if (plan.blocker.isEmpty()) plan.blocker = what;
        return plan;
    };

    if (previous == nullptr || next == nullptr) return reject("no previous build");
    // Table 3.7, row 5: a custom full config is handed to the core verbatim and has
    // no slots at all.
    if (previous->customFullConfig || next->customFullConfig) return reject("custom full config");
    // Table 3.7, row 5: an extra-core process is started and stopped by Start/Stop,
    // not by SwapOutbounds.
    const bool prevExtra = !previous->extraCoreData->path.isEmpty();
    const bool nextExtra = !next->extraCoreData->path.isEmpty();
    if (prevExtra || nextExtra) return reject("need_extra_process");
    // Table 3.7, row 6: the Tun address is an argument of Start, not part of the
    // config the swap replaces.
    if (previous->tunIPv4CIDR != next->tunIPv4CIDR) return reject("tun_ipv4_cidr");
    // The Xray sidecar of a selector profile starts cold; the core decides that per
    // instance, so crossing between the two modes needs a fresh one.
    if (previous->autoSelectors.isEmpty() != next->autoSelectors.isEmpty()) return reject("xray_lazy_start");
    if (previous->xrayLazyStart != next->xrayLazyStart ||
        previous->xrayIdleSeconds != next->xrayIdleSeconds ||
        previous->xrayFullIdleSeconds != next->xrayFullIdleSeconds) {
        return reject("xray_idle");
    }
    // The slots themselves are created by Start and never added or removed later.
    // This is what catches a warp toggle (warp-bypass appears or goes), a rule
    // outbound being added or removed (rslot-<k>) and an Xray bridge appearing in a
    // chain (<chain>-tail) - table 3.7 rows 4 and 6.
    if (slotNames(previous) != slotNames(next)) return reject("slots");

    // Everything outside `outbounds` / `endpoints` has to be identical: the running
    // instance keeps it. Table 3.7 rows 4-6 all land here.
    //   log/certificate/experimental - log level, cert store, clash api, cache file
    //   ntp                          - NTP server and its detour
    //   dns                          - servers and rules; the profile's own server
    //                                  domains moved into the phantom-direct-domains
    //                                  rule-set file precisely so this stays put
    //   inbounds                     - Tun on/off, ports, strict route, the stable
    //                                  Xray bridge inbounds
    //   route                        - rules, rule_set, final, find_process
    static const char *const sections[] = {"log", "ntp", "certificate", "experimental", "inbounds", "dns", "route"};
    for (const char *section : sections) {
        const QString key = QString::fromLatin1(section);
        if (sectionJson(previous->coreConfig, key) == sectionJson(next->coreConfig, key)) continue;

        // Phase B (3.6): route.rules and dns.rules can be replaced in place, so a
        // difference confined to them is not a restart. Anything else in those
        // sections (rule_set, final, servers, inbound list) still is. A core that has
        // already refused ReplaceRules once does not get asked again.
        const bool rulesOnly = !replace_rules_unavailable_ &&
                               (key == QStringLiteral("route") || key == QStringLiteral("dns")) &&
                               withoutRules(previous->coreConfig, key) == withoutRules(next->coreConfig, key);
        if (!rulesOnly) return reject(key);
        if (key == QStringLiteral("route"))
            plan.routeRulesJson = arrayJson(next->coreConfig.value("route").toObject().value("rules").toArray());
        else
            plan.dnsRulesJson = arrayJson(next->coreConfig.value("dns").toObject().value("rules").toArray());
    }
    return plan;
}

bool MainWindow::build_unchanged(const std::shared_ptr<Configs::BuildConfigResult> &previous,
                                 const std::shared_ptr<Configs::BuildConfigResult> &next) const {
    if (previous == nullptr || next == nullptr) return false;
    return swapFingerprint(previous) == swapFingerprint(next);
}

bool MainWindow::running_build_uses(int profileID) const {
    if (lastBuild_ == nullptr || profileID < 0) return false;
    if (running != nullptr && running->id == profileID) return true;
    // chainGroups is exactly "which user-visible profiles the running config was
    // built out of" — that is what it credits traffic to.
    for (const auto &group : lastBuild_->chainGroups) {
        for (const auto &profile : group.profiles) {
            if (profile != nullptr && profile->id == profileID) return true;
        }
    }
    return false;
}

bool MainWindow::swap_needs_full_restart(int profileID) {
    if (running == nullptr || lastBuild_ == nullptr) return true;
    if (!Configs::dataManager->settingsRepo->core_running) return true;
    auto ent = Configs::dataManager->profilesRepo->GetProfile(profileID);
    if (ent == nullptr) return true;
    // Thrown away again: building is pure now that the rule-set file is written by
    // whoever actually starts the config.
    const auto candidate = Configs::BuildSingBoxConfig(ent, config_generation_ + 1, stableBuild_);
    if (!candidate->error.isEmpty()) return true;
    return !SwapEligibility(lastBuild_, candidate).hot();
}

// ------------------------------------------------------------------- the swap

SwapOutcome MainWindow::profile_switch(const std::shared_ptr<Configs::Profile> &ent,
                                       const std::shared_ptr<Configs::BuildConfigResult> &result,
                                       const SwapPlan &plan, const QString &reason, bool interrupt) {
    const auto &settings = *Configs::dataManager->settingsRepo;
    const auto previous = running;
    const auto previousBuild = lastBuild_;
    const int previousGeneration = previousBuild == nullptr ? 0 : previousBuild->generation;

    // The dns section points at this file rather than carrying the profile's server
    // domains inline, so it has to hold the new profile's domains before anything
    // of the new generation dials out. If the switch then fails, the old generation
    // keeps carrying the traffic, so the file has to go back to its domains.
    //
    // While the old generation drains (interrupt off) it may still resolve its own
    // server, so its domains stay in the file alongside the new ones; the next
    // build rewrites the file anyway. With interrupt on the old generation is
    // gone at once and only the new domains are needed.
    QStringList domains = result->directDomains;
    if (!interrupt && previousBuild != nullptr) {
        for (const auto &domain : previousBuild->directDomains) {
            if (!domains.contains(domain)) domains << domain;
        }
    }
    Configs::WriteDirectDomainsRuleSet(domains);
    auto restoreDirectDomains = [&previousBuild] {
        if (previousBuild != nullptr) Configs::WriteDirectDomainsRuleSet(previousBuild->directDomains);
    };

    // Phase B first: the new generation's outbounds are named by the new rules, so
    // the rules have to be in place before the slots move. A core without phase B
    // answers with an error - then the fix is the full restart we were avoiding.
    QElapsedTimer took;
    took.start();

    bool rulesReplaced = false;
    if (plan.needsRuleReplacement()) {
        bool rpcOK = false;
        const QString error = defaultClient->ReplaceRules(&rpcOK, plan.routeRulesJson, plan.dnsRulesJson);
        if (!rpcOK || !error.isEmpty()) {
            // Either the core has no phase B, or the new rules were refused. Some of
            // them may already be in place, so the only clean state from here is a
            // fresh instance (design 3.6: the fallback has to be robust).
            MW_show_log(QString("[swap] ReplaceRules failed: %1 — falling back to a full restart")
                            .arg(error.isEmpty() ? QStringLiteral("IPC error") : error));
            // Latched only when the core says it has no phase B at all (the stub's
            // answer, or a sing-box without the patch). A per-request refusal -
            // "the new rules need process matching", "the DNS rules were already
            // replaced" - says nothing about the next rules-only edit, and an IPC
            // error even less; latching on those would restart every later edit
            // of the session for nothing.
            if (error.contains(QStringLiteral("ReplaceRules needs a sing-box built with")) ||
                error.contains(QStringLiteral("Router.ReplaceRules"))) {
                replace_rules_unavailable_ = true;
            }
            restoreDirectDomains();
            return SwapOutcome::RestartNeeded;
        }
        rulesReplaced = true;
    }

    // Pure-rule fast path: only route/dns rules changed for the same running
    // profile and outbounds/Xray bridges stayed identical. Keep the running
    // generation and connections intact without allocating fresh ports or
    // rebuilding Xray.
    if (rulesReplaced && previous != nullptr && previous->id == ent->id &&
        previousBuild != nullptr && build_unchanged(previousBuild, result) &&
        !reason.startsWith(QStringLiteral("auto selector"))) {
        previousBuild->coreConfig.insert(QStringLiteral("route"), result->coreConfig.value(QStringLiteral("route")));
        previousBuild->coreConfig.insert(QStringLiteral("dns"), result->coreConfig.value(QStringLiteral("dns")));
        previousBuild->directDomains = result->directDomains;
        Configs::WriteDirectDomainsRuleSet(result->directDomains);

        MW_show_log(">>>>>>>> " + tr("Rules updated in place for %1").arg(ent->outbound->DisplayTypeAndName()) +
                    " [" + (reason.isEmpty() ? QStringLiteral("rules") : reason) + "] " +
                    QString("(gen %1 kept, %2 ms)").arg(previousGeneration).arg(took.elapsed()));

        runOnUiThread([] {
            Configs_zapret::ZapretManager::WriteRuleHosts(
                Configs::dataManager->routesRepo->GetRouteProfile(Configs::dataManager->settingsRepo->current_route_id));
            Configs_zapret::ZapretManager::Instance()->SyncWithSettings();
        });
        runOnUiThread([this] { refresh_status(); });
        return SwapOutcome::Applied;
    }

    libcore::SwapOutboundsReq req;
    req.generation = result->generation;
    for (const auto &json : result->genEndpoints) req.endpoints.push_back(json.toStdString());
    for (const auto &json : result->genOutbounds) req.outbounds.push_back(json.toStdString());
    for (const auto &slot : result->slotTargets) {
        libcore::SlotTarget target;
        target.slot = slot.slot.toStdString();
        target.target = slot.target.toStdString();
        req.slot_targets.push_back(target);
    }
    req.interrupt_existing = interrupt;
    // Draining only means anything while the old connections are kept; with
    // interrupt on, the old generation goes at once.
    req.drain_seconds = interrupt ? 0 : std::max(0, settings.swap_drain_seconds);
    req.retire_generation = previousGeneration;
    // Xray of the new generation: the same fields Start gets, on a fresh set of
    // bridge ports, so the old sidecar can keep serving what still drains.
    req.xray_config = QJsonObject2QString(result->xrayConfig, true).toStdString();
    req.need_xray = !result->xrayConfig.isEmpty();
    for (const auto &full : result->xrayFullConfigs) req.xray_full_configs.push_back(full.toStdString());
    if (req.need_xray || !req.xray_full_configs.empty()) {
        req.xray_outbound_dns_address = ("127.0.0.1:" + QString::number(settings.core_dns_in_port)).toStdString();
        req.xray_outbound_dns_strategy = Configs::getXrayOutboundDomainStrategy().toStdString();
        if (auto selector = ent->AutoSelector(); selector != nullptr) {
            req.xray_lazy_start = true;
            req.xray_idle_seconds = std::max(120, selector->intervalSec * 2);
            req.xray_full_idle_seconds = 0;
        }
    }

    bool rpcOK = false;
    int appliedMs = 0;
    const QString error = defaultClient->SwapOutbounds(&rpcOK, req, &appliedMs);
    if (!rpcOK || !error.isEmpty()) {
        MW_show_log("<<<<<<<< " + tr("Switch failed: %1").arg(error.isEmpty() ? QStringLiteral("IPC error") : error));
        restoreDirectDomains();
        if (rulesReplaced) {
            // The instance already runs the new rules while everything the GUI
            // remembers - lastBuild_, the rule-set file just put back - is the
            // old profile's. "The state does not change" no longer holds for the
            // rules half, and the next eligibility check would compare against
            // rules the core no longer has. Phase-B trouble is a full restart.
            MW_show_log(QString("[swap] the rules were already replaced (generation %1); the instance is "
                                "half switched, so a full restart follows")
                            .arg(result->generation));
            return SwapOutcome::RestartNeeded;
        }
        if (!rpcOK) {
            // No answer within the RPC's 30 s window. The core may well have
            // applied the swap by now, in which case it is one generation ahead of
            // what this side believes and every later swap would be refused
            // (a generation must be newer than the live one) until a fresh Start.
            // Not knowing is the same as being out of step: restart.
            MW_show_log(QString("[swap] no answer to SwapOutbounds for generation %1; the live generation "
                                "is unknown, so a full restart follows")
                            .arg(result->generation));
            return SwapOutcome::RestartNeeded;
        }
        // The core refused, and the old generation was never touched: the tunnel is
        // still up on the old server. Leave the state alone (design 3.4, negative
        // test 6) - a full restart would only take a working tunnel down over a
        // config the core has just refused.
        return SwapOutcome::Kept;
    }
    if (appliedMs <= 0) appliedMs = static_cast<int>(took.elapsed());

    // ------------------------------------------------------------- bookkeeping
    // The traffic loop is live throughout a swap (a Start had stopped it first),
    // and its UpdateAll walks the groups by reference under loop_mutex - so the
    // groups are replaced under the same lock, and the old generation's dirty
    // per-profile totals (up to ten seconds of traffic) are written out first
    // rather than dropped with the groups. PersistTraffic takes the mutex itself.
    Stats::trafficLooper->PersistTraffic();
    {
        QMutexLocker lock(&Stats::trafficLooper->loop_mutex);
        Stats::trafficLooper->SetChainGroups(result->chainGroups);
    }
    Stats::trafficLooper->loop_enabled = true;
    Stats::connection_lister->suspend = false;
    Stats::autoSelectorMonitor->SetBuild(result->autoSelectors);
    if (!result->autoSelectors.isEmpty()) {
        const auto &info = result->autoSelectors.first();
        if (auto selector = ent->AutoSelector(); selector != nullptr) {
            QList<int> builtIDs;
            QHash<int, QString> names;
            for (const auto &[tag, member] : info.members) {
                if (member == nullptr) continue;
                builtIDs << member->id;
                names.insert(member->id, member->outbound ? member->outbound->DisplayName() : member->name);
            }
            const auto now = QDateTime::currentSecsSinceEpoch();
            selector->lastBuilt = builtIDs;
            selector->lastBuiltAt = now;
            selector->RecordHistory(builtIDs, names, now);
            Configs::dataManager->profilesRepo->Save(ent);
            MW_show_log(tr("[Auto selector] Running the best %1 of %2 ranked profiles.")
                            .arg(builtIDs.size())
                            .arg(selector->pool.size()));
        }
    }

    Configs::dataManager->settingsRepo->UpdateStartedId(ent->id);
    running = ent;
    last_running_profile_id = ent->id;
    lastBuild_ = result;
    stableBuild_.xrayToSingBridges = result->xrayToSingBridges;
    config_generation_ = result->generation;

    MW_show_log(">>>>>>>> " + tr("Switching to %1").arg(ent->outbound->DisplayTypeAndName()) +
                " [" + (reason.isEmpty() ? QStringLiteral("user") : reason) + "] " +
                QString("(hot, gen %1, %2 ms)").arg(result->generation).arg(appliedMs));

    // Zapret's packet filter must exclude the servers of the profile that is now
    // carrying the traffic, or it would deform the tunnel's own packets.
    runOnUiThread([] {
        Configs_zapret::ZapretManager::WriteRuleHosts(
            Configs::dataManager->routesRepo->GetRouteProfile(Configs::dataManager->settingsRepo->current_route_id));
        Configs_zapret::ZapretManager::Instance()->SyncWithSettings();
    });

    const int previousID = previous == nullptr ? -1 : previous->id;
    runOnUiThread([=, this] {
        refresh_status();
        QList<int> touched{ent->id};
        if (previousID >= 0 && previousID != ent->id) touched << previousID;
        refresh_proxy_list(touched);
        refresh_auto_selector_view();
    });

    // The exit address changed, so the country badge has to be re-read. Off the UI
    // thread - this is an HTTP request.
    const int switchedID = ent->id;
    runOnNewThread([=, this] {
        auto resp = NetworkRequestHelper::HttpGet("http://ip-api.com/json/", false, true);
        if (!resp.error.isEmpty()) return;
        QJsonDocument doc = QJsonDocument::fromJson(resp.data);
        if (!doc.isObject()) return;
        const QJsonObject obj = doc.object();
        const QString info = QString("%1 %2, %3").arg(CountryCodeToFlag(obj["countryCode"].toString()),
                                                      obj["country"].toString(), obj["city"].toString());
        runOnUiThread([=, this] {
            if (running == nullptr || running->id != switchedID) return;
            running->runningCountryInfo = info;
            refresh_status();
        });
    });

    return SwapOutcome::Applied;
}
