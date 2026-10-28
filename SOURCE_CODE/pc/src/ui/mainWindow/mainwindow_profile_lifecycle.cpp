#include "include/ui/mainwindow.h"

#include "include/ui/mainWindow/TestRunner.h"

#include "include/stats/traffic/TrafficLooper.hpp"
#include "include/stats/traffic/TrafficStatsManager.hpp"
#include "include/stats/autoselector/AutoSelectorMonitor.hpp"
#include "include/configs/AutoSelectorPlan.h"
#include "include/api/RPC.h"
#include "include/global/Logger.hpp"
#include "include/ui/utils/MessageBoxTimer.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QPushButton>
#include <QMessageBox>
#include <QJsonDocument>
#include <QFile>
#include <QRegularExpression>

#include "include/configs/generate.h"
#include "include/configs/common/xrayStreamSetting.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/configs/zapret/ZapretManager.h"

#include "include/sys/Process.hpp"
#include "include/sys/NetGuard.h"

#include <algorithm>
#include <memory>

using namespace API;

void MainWindow::setup_rpc(QLocalSocket *socket) {
    // The Client is never recreated, only its connection swapped, so worker threads
    // holding `defaultClient` never touch freed memory.
    defaultClient->Reconnect(socket);

    // Loopers run for the lifetime of the app, start only once
    if (!rpc_started) {
        rpc_started = true;
        runOnNewThread([=, this] { Stats::trafficLooper->Loop(); });
        runOnNewThread([=, this] { Stats::connection_lister->Loop(); });
        runOnNewThread([=, this] { Stats::autoSelectorMonitor->Loop(); });
    }
}

bool MainWindow::set_system_dns(bool set, bool save_set) {
    if (!Configs::dataManager->settingsRepo->enable_dns_server) {
        MW_show_log(tr("You need to enable hijack DNS server first"));
        return false;
    }
    if (!get_elevated_permissions(ExitReason::RestartWithDns)) {
        return false;
    }
    bool rpcOK;
    QString res;
    if (set) {
        res = defaultClient->SetSystemDNS(&rpcOK, false);
    } else {
        res = defaultClient->SetSystemDNS(&rpcOK, true);
    }
    if (!rpcOK) {
        MW_show_log(tr("Failed to set system dns: ") + res);
        return false;
    }
    if (save_set) Configs::dataManager->settingsRepo->system_dns_set = set;
    return true;
}

int MainWindow::get_profile_to_start() {
    const auto ents = get_now_selected_list();
    if (ents.size() == 1) {
        return ents.first();
    }
    if (ents.isEmpty()) {
        if (last_running_profile_id >= 0 && Configs::dataManager->profilesRepo->GetProfile(last_running_profile_id) != nullptr) {
            return last_running_profile_id;
        }
        const int rememberId = Configs::dataManager->settingsRepo->remember_id;
        if (rememberId >= 0 && Configs::dataManager->profilesRepo->GetProfile(rememberId) != nullptr) {
            return rememberId;
        }
        const auto currentGroup = Configs::dataManager->groupsRepo->CurrentGroup();
        if (currentGroup) {
            const auto profiles = currentGroup->Profiles();
            if (!profiles.isEmpty()) {
                const int firstId = profiles.first();
                if (Configs::dataManager->profilesRepo->GetProfile(firstId) != nullptr) {
                    return firstId;
                }
            }
        }
    }
    return -1;
}

bool MainWindow::handleXrayGeoAssetError(const QString& error, const QString& contextName) {
    // Two geoip/geosite failures surface here: the .dat is not installed ("failed to
    // open geoip.dat"), or it lacks the category ("failed to load code cn ...: EOF").
    const bool refGeoip = error.contains("geoip.dat");
    const bool refGeosite = error.contains("geosite.dat");
    if (!refGeoip && !refGeosite) return false;

    runOnUiThread([=, this] {
        // A batch test can raise this for many profiles at once — only act once.
        if (m_xrayGeoAssetBusy) return;
        m_xrayGeoAssetBusy = true;
        // Small delay so any in-flight UI teardown (e.g. Connecting -> idle)
        // settles before the modal prompt appears.
        setTimeout([=, this] {
            const QString base = Configs::GetBasePath();
            const bool haveGeoip = QFile::exists(base + "/geoip.dat");
            const bool haveGeosite = QFile::exists(base + "/geosite.dat");

            const bool geoipLacksCategory = refGeoip && haveGeoip;
            const bool geositeLacksCategory = refGeosite && haveGeosite;
            if (geoipLacksCategory || geositeLacksCategory) {
                const QString whichFile = geositeLacksCategory ? "geosite.dat" : "geoip.dat";
                const QString ruleType = geositeLacksCategory ? "geosite" : "geoip";

                QString category;
                QRegularExpression re(QStringLiteral("code\\s+(\\S+)\\s+from"));
                const auto m = re.match(error);
                if (m.hasMatch()) category = m.captured(1);
                const QString needed = category.isEmpty()
                    ? tr("a required category")
                    : QStringLiteral("%1:%2").arg(ruleType, category);

                MessageBoxWarning(
                    tr("Geo asset missing category"),
                    tr("The Xray config \"%1\" needs \"%2\", but the installed %3 does "
                       "not contain it.\n\n"
                       "Re-downloading from the same source will not fix this — the data "
                       "file does not include that category. Set the GeoIP/GeoSite asset "
                       "URL in Settings to a source that provides \"%2\", then delete %3 "
                       "from the app folder and download it again.")
                        .arg(contextName, needed, whichFile));
                m_xrayGeoAssetBusy = false;
                return;
            }

            // Case 1: the referenced asset file is missing -> offer to download it.
            if (QMessageBox::question(this, tr("Geo asset files required"),
                    tr("The Xray config \"%1\" uses geoip/geosite routing rules, but the "
                       "required data files (geoip.dat / geosite.dat) are not installed.\n\n"
                       "Download them now?").arg(contextName)) != QMessageBox::Yes) {
                m_xrayGeoAssetBusy = false;
                return;
            }

            runOnNewThread([=, this] {
                QString dlErr;
                if (!haveGeoip) {
                    auto e = NetworkRequestHelper::DownloadAsset(Configs::dataManager->settingsRepo->xray_geoip_url, "geoip.dat");
                    if (!e.isEmpty()) dlErr += "geoip.dat: " + e + "\n";
                }
                if (!haveGeosite) {
                    auto e = NetworkRequestHelper::DownloadAsset(Configs::dataManager->settingsRepo->xray_geosite_url, "geosite.dat");
                    if (!e.isEmpty()) dlErr += "geosite.dat: " + e + "\n";
                }
                runOnUiThread([=, this] {
                    m_xrayGeoAssetBusy = false;
                    if (!dlErr.isEmpty()) {
                        MessageBoxWarning(tr("Geo asset download failed"), dlErr);
                    } else {
                        MW_show_log(tr("Downloaded Xray geo asset files."));
                        QMessageBox::information(this, tr("Geo assets installed"),
                            tr("Geo data files were downloaded successfully.\n\n"
                               "Please try again."));
                    }
                });
            });
        }, this, 300);
    });
    return true;
}

void MainWindow::profile_start(int _id, const QString &reason) {
    if (Configs::dataManager->settingsRepo->prepare_exit) return;
#ifdef Q_OS_LINUX
    if (Configs::dataManager->settingsRepo->enable_dns_server && Configs::dataManager->settingsRepo->dns_server_listen_port <= 1024) {
        if (!get_elevated_permissions()) {
            MW_show_log(QString("Failed to get admin access, cannot listen on port %1 without it").arg(Configs::dataManager->settingsRepo->dns_server_listen_port));
            return;
        }
    }
#endif

    std::shared_ptr<Configs::Profile> ent = nullptr;
    if (_id >= 0) {
        ent = Configs::dataManager->profilesRepo->GetProfile(_id);
    } else {
        const int startId = get_profile_to_start();
        if (startId >= 0) {
            ent = Configs::dataManager->profilesRepo->GetProfile(startId);
        }
    }
    // v2: hot swap — a restart after a core exit owns a traffic hold that only a
    // successful Start releases. If the profile cannot be started at all (gone,
    // archived), nothing else would ever lift it.
    const auto abandonRestart = [&reason] {
        if (reason == QStringLiteral("core started")) Configs_sys::NetGuard::Release("no profile to restart");
    };
    if (ent == nullptr) {
        abandonRestart();
        return;
    }

    // Enter in select mode picks the profile instead of starting it, so it must not
    // become the last running one either.
    if (select_mode) {
        finish_select_mode(ent->id);
        return;
    }

    last_running_profile_id = ent->id;

    const auto group = Configs::dataManager->groupsRepo->GetGroup(ent->gid);
    if (group == nullptr || group->archive) {
        abandonRestart();
        return;
    }

    // A selector with more candidates than it can run must rank before the config is
    // built, and measuring blocks - so hop off the UI thread and come back to start.
    if (ent->type == "autoselector" && !auto_selector_ranked) {
        const auto plan = Configs::PlanAutoSelector(ent);
        if (plan.error.isEmpty() && plan.needsRanking) {
            auto_selector_ranked = true;
            const int startId = ent->id;
            runOnNewThread([=, this] {
                rank_auto_selector(ent);
                runOnUiThread([=, this] {
                    auto_selector_ranked = false;
                    profile_start(startId, reason);
                });
            });
            return;
        }
    }
    auto_selector_ranked = false;

    // v2: hot swap (design 3.4) — when a profile is already running on a live core
    // and nothing outside `outbounds` changes, the next generation of outbounds can
    // be created inside the running instance and the slots pointed at it, instead of
    // tearing the instance (and with it the Tun adapter) down.
    //
    // A config meant for `Start` is always generation 1: Start carries no generation
    // field, so a fresh instance can only assume that.
    // Read here, consumed only once mu_starting is ours (below): a fallback
    // restart that loses the lock to another start must keep its one-shot for
    // the retry, or the retry would swap again into the same refusal.
    const bool swapForbidden = swap_forbidden_once_;
    std::shared_ptr<Configs::BuildConfigResult> result;
    SwapPlan swapPlan;
    bool hotSwap = false;
    if (!swapForbidden && running != nullptr && lastBuild_ != nullptr &&
        Configs::dataManager->settingsRepo->core_running) {
        result = Configs::BuildSingBoxConfig(ent, config_generation_ + 1, stableBuild_);
        if (result->error.isEmpty()) {
            swapPlan = SwapEligibility(lastBuild_, result);
            hotSwap = swapPlan.hot();
            if (!hotSwap) MW_show_log(QString("[swap] full restart needed: %1 differs").arg(swapPlan.blocker));
        }
    }
    // A rebuild of the running profile that comes out identical has nothing to
    // apply: the swap would only retire a generation that is this one and, with
    // the default "drop connections", cut every connection through the proxy for
    // it. That is what a settings dialog closed with OK, or a profile saved
    // without changes, used to trigger. Same profile only - a different profile
    // that happens to build identically is still the user asking for *that* one
    // to be the running one. Automatic reasons are let through: their generation
    // is dead by definition, and a fresh one is the point even when identical.
    if (hotSwap && !swapPlan.needsRuleReplacement() && !reason.startsWith("auto selector") &&
        running->id == ent->id && build_unchanged(lastBuild_, result)) {
        MW_show_log(QString("[swap] nothing changed: %1 keeps generation %2")
                        .arg(ent->outbound->DisplayTypeAndName())
                        .arg(config_generation_));
        return;
    }
    if (!hotSwap) {
        swapPlan = {};
        result = Configs::BuildSingBoxConfig(ent, 1, {});
    }
    if (!result->error.isEmpty()) {
        MessageBoxWarning(tr("BuildConfig return error"), result->error);
        return;
    }
    // The auto-selector's own server is already dead when it asks for a rebuild, and
    // so is the one a watchdog restart replaces: never keep those connections.
    const bool swapInterrupt = Configs::dataManager->settingsRepo->swap_interrupt_connections ||
                               reason.startsWith("auto selector");

    auto profile_start_stage2 = [=, this] {
        libcore::LoadConfigReq req;
        req.core_config = QJsonObject2QString(result->coreConfig, true).toStdString();
        req.tun_ipv4_cidr = result->tunIPv4CIDR.toStdString();
        req.disable_stats = Configs::dataManager->settingsRepo->disable_traffic_stats;
        req.xray_config = QJsonObject2QString(result->xrayConfig, true).toStdString();
        req.need_xray = !result->xrayConfig.isEmpty();
        for (const auto &full : result->xrayFullConfigs) req.xray_full_configs.push_back(full.toStdString());
        if (req.need_xray || !req.xray_full_configs.empty()) {
            // Resolution is wired in the core (ThroneWiring), not baked into the config: point
            // it at sing-box's loopback DNS-in. Test instances leave these empty.
            req.xray_outbound_dns_address = ("127.0.0.1:" + QString::number(Configs::dataManager->settingsRepo->core_dns_in_port)).toStdString();
            req.xray_outbound_dns_strategy = Configs::getXrayOutboundDomainStrategy().toStdString();
            if (auto selector = ent->AutoSelector(); selector != nullptr) {
                // A pool's Xray members may be probe-only, so let the sidecar stay cold between
                // dials. The idle window must outlast the probe interval or it restarts every round.
                req.xray_lazy_start = true;
                req.xray_idle_seconds = std::max(120, selector->intervalSec * 2);
                // Resident on purpose: recycling would only put an instance build in
                // front of every failover.
                req.xray_full_idle_seconds = 0;
            }
        }
        if (!result->extraCoreData->path.isEmpty())
        {
            req.need_extra_process = true;
            req.extra_process_path = result->extraCoreData->path.toStdString();
            req.extra_process_args = result->extraCoreData->args.toStdString();
            req.extra_process_conf = result->extraCoreData->config.toStdString();
            req.extra_no_out = result->extraCoreData->noLog;
        }
        // v2: hot swap — the dns section points at this rule-set file instead of
        // inlining the profile's server domains, so it has to hold this profile's
        // domains before the core resolves anything.
        Configs::WriteDirectDomainsRuleSet(result->directDomains);
        bool rpcOK;
        const QString error = defaultClient->Start(&rpcOK, req);
        if (!rpcOK) {
            return false;
        }
        if (!error.isEmpty()) {
            // Fail now and let handleXrayGeoAssetError prompt asynchronously; blocking to
            // download would trip the "no response" restart prompt. Starting again picks them up.
            if (handleXrayGeoAssetError(error, ent->outbound->DisplayTypeAndName())) {
                return false;
            }
            if (error.contains("Fwpm", Qt::CaseInsensitive)) {
                runOnUiThread([=, this] {
                    MessageBoxWarning(
                        tr("Strict routing unavailable"),
                        tr("Windows could not enable strict routing. Open Tun Settings, "
                           "disable Strict Route, and start the profile again.\n\n"
                           "Disabling Strict Route may cause DNS leaks.\n\nError: %1").arg(error));
                });
                return false;
            }
            if (error.contains("configure tun interface")) {
                runOnUiThread([=, this] {

                    QMessageBox msg(
                        QMessageBox::Information,
                        tr("Tun device misbehaving"),
                        tr("If you have trouble starting VPN, you can force reset Core process here and then try starting the profile again. The error is %1").arg(error),
                        QMessageBox::NoButton,
                        this
                    );
                    msg.addButton(tr("Reset"), QMessageBox::ActionRole);
                    auto cancel = msg.addButton(tr("Cancel"), QMessageBox::ActionRole);

                    msg.setDefaultButton(cancel);
                    msg.setEscapeButton(cancel);

                    int r = msg.exec() - 2;
                    if (r == 0) {
                        StopVPNProcess();
                    }
                });
                return false;
            }
            runOnUiThread([=, this] { MessageBoxWarning("LoadConfig return error", error); });
            return false;
        }
        // v2: hot swap — the tunnel is up again, so the traffic hold has done its job
        // (design 3.5: release after a successful Start).
        guard_held_for_restart_ = false;
        Configs_sys::NetGuard::Release("profile started");
        // A fresh instance means fresh slots: the generation counter starts over, and
        // this build is the one every later build is compared against.
        config_generation_ = result->generation;
        lastBuild_ = result;
        stableBuild_.xrayToSingBridges = result->xrayToSingBridges;
        // A different instance may well have phase B even if the last one did not.
        replace_rules_unavailable_ = false;

        Stats::trafficLooper->SetChainGroups(result->chainGroups);
        Stats::trafficLooper->loop_enabled = true;
        Stats::connection_lister->suspend = false;
        Stats::autoSelectorMonitor->SetBuild(result->autoSelectors);
        if (!result->autoSelectors.isEmpty()) {
            const auto& info = result->autoSelectors.first();
            if (auto selector = ent->AutoSelector(); selector != nullptr) {
                QList<int> builtIDs;
                QHash<int, QString> names;
                for (const auto& [tag, member] : info.members) {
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
        if (Configs::dataManager->settingsRepo->spmode_system_proxy) set_system_proxy(true);

        // Zapret rides along with the connection rather than with the program: its packet filter
        // has to exclude the servers of the profile that just started, or it would deform the
        // tunnel's own packets. Done on the UI thread — that is where its process lives.
        runOnUiThread([] {
            Configs_zapret::ZapretManager::WriteRuleHosts(
                Configs::dataManager->routesRepo->GetRouteProfile(Configs::dataManager->settingsRepo->current_route_id));
            Configs_zapret::ZapretManager::Instance()->SyncWithSettings();
        });

        runOnUiThread([=, this] {
            refresh_status();
            refresh_proxy_list({ent->id});
            // Reveals the Tools entry and seeds the data-view panel before the
            // first poll lands, so a selector never starts up invisibly.
            refresh_auto_selector_view();

            auto resp = NetworkRequestHelper::HttpGet("http://ip-api.com/json/", false, true);
            if (resp.error.isEmpty()) {
                QJsonDocument doc = QJsonDocument::fromJson(resp.data);
                if (doc.isObject()) {
                    QJsonObject obj = doc.object();
                    QString city = obj["city"].toString();
                    QString countryName = obj["country"].toString();
                    QString countryCode = obj["countryCode"].toString();
                    if (running) running->runningCountryInfo = QString("%1 %2, %3").arg(CountryCodeToFlag(countryCode), countryName, city);
                    refresh_status();
                }
            }
        });

        return true;
    };

    if (!mu_starting.tryLock()) {
        MessageBoxWarning(software_name, tr("Another profile is starting..."));
        return;
    }
    if (!mu_stopping.tryLock()) {
        MessageBoxWarning(software_name, tr("Another profile is stopping..."));
        mu_starting.unlock();
        return;
    }
    mu_stopping.unlock();
    // v2: the one-shot is spent now that this start owns the lock.
    swap_forbidden_once_ = false;

    // check core state
    if (!Configs::dataManager->settingsRepo->core_running) {
        runOnThread(
            [=, this] {
                MW_show_log(tr("Try to start the config, but the core has not listened to the RPC port, so restart it..."));
                LOG_WARN(QString("core not running when profile %1 was asked to start (%2); restarting the core")
                             .arg(ent->id)
                             .arg(reason.isEmpty() ? QStringLiteral("user") : reason));
                core_process->start_profile_when_core_is_up = ent->id;
                core_process->Restart();
            },
            DS_cores);
        mu_starting.unlock();
        return; // let CoreProcess call profile_start when core is up
    }

    // timeout message
    const auto restartMsgbox = new QMessageBox(QMessageBox::Question, software_name, tr("If there is no response for a long time, it is recommended to restart the software."),
                                         QMessageBox::Yes | QMessageBox::No, this);
    connect(restartMsgbox, &QMessageBox::accepted, this, [=,this] { MW_dialog_message(MwMessage::RestartProgram, {}); });
    // v2: hot swap — a swap waits on SwapOutbounds, which creates and starts every
    // outbound of the new generation synchronously (wireguard/tailscale can take
    // seconds), so it gets the RPC's own 30 s window.
    const auto restartMsgboxTimer = new MessageBoxTimer(this, restartMsgbox, hotSwap ? 30000 : 10000);

    // Show the "Connecting" state until the start resolves below.
    runOnUiThread([this] {
        m_profileConnecting = true;
        refresh_startstop_button();
    });

    // v2: a restart nobody clicked must never stop at a modal dialog.
    const bool askOnSwapFailure = !reason.startsWith("auto selector") && reason != QStringLiteral("core started");

    runOnNewThread([=, this] {
        SwapOutcome outcome = SwapOutcome::Applied;
        if (hotSwap) {
            // v2: hot swap — no Stop, no Start, no gap: profile_switch logs its own
            // ">>>>>>>> Switching to ..." line and does all the bookkeeping. It never
            // restarts anything itself, because mu_starting is still held here.
            outcome = profile_switch(ent, result, swapPlan, reason, swapInterrupt);
        } else {
            // stop current running
            if (running != nullptr) {
                // v2: between Stop and the next Start there is no Tun adapter, no
                // route and no WFP filter of sing-tun's - every application would
                // reach the internet directly. Hold the traffic across that gap
                // (design 3.5); profile_start_stage2 releases it on success.
                //
                // V2-301: fail-closed. Hold() reports whether the WFP block
                // actually engaged; without it the restart would send every
                // application directly during the gap while the GUI believed
                // the machine was held. The current profile keeps running
                // instead, and the user is told why.
                if (!Configs_sys::NetGuard::Hold(reason.isEmpty() ? QStringLiteral("profile restart") : reason)) {
                    MW_show_log("<<<<<<<< " + tr("Restart cancelled: traffic hold unavailable "
                                                "(WFP failed to engage), the current profile keeps running"));
                    mu_starting.unlock();
                    // Same UI cleanup the normal tail does; the swap-outcome
                    // handling below it does not apply to an aborted restart.
                    runOnUiThread([=, this] {
                        restartMsgboxTimer->cancel();
                        restartMsgboxTimer->deleteLater();
                        restartMsgbox->deleteLater();
                        m_profileConnecting = false;
                        refresh_startstop_button();
                    });
                    return;
                }
                guard_held_for_restart_ = true;
                profile_stop(false, false, true);
                mu_stopping.lock();
                mu_stopping.unlock();
            }
            // do start
            MW_show_log(">>>>>>>> " + tr("Starting profile %1").arg(ent->outbound->DisplayTypeAndName()) +
                        " [" + (reason.isEmpty() ? QStringLiteral("user") : reason) + "]");
            if (!profile_start_stage2()) {
                MW_show_log("<<<<<<<< " + tr("Failed to start profile %1").arg(ent->outbound->DisplayTypeAndName()));
                // The start failed, so there is no tunnel to release into. The hold
                // stays and its own safety timer (guard_hold_timeout_sec) lifts it,
                // rather than a failed restart quietly opening a direct path.
                guard_held_for_restart_ = false;
            }
        }
        mu_starting.unlock();
        // cancel timeout
        runOnUiThread([=, this] {
            restartMsgboxTimer->cancel();
            restartMsgboxTimer->deleteLater();
            restartMsgbox->deleteLater();
            // Start has resolved (success or failure); leave the Connecting state.
            m_profileConnecting = false;
            refresh_startstop_button();

            // v2: hot swap — acted on here, after mu_starting was released above, so
            // a fallback restart can actually take the lock.
            //
            // A refused swap for an automatic reason restarts without asking: the
            // auto selector only asks for a rebuild once its built members are
            // dead, so "kept" would keep a dead generation carrying the traffic
            // and the monitor would hit the same refusal every round. Before the
            // hot swap existed the same event was a full restart onto fresh
            // members, and that is what it falls back to.
            const bool automatic = reason.startsWith("auto selector");
            if (outcome == SwapOutcome::RestartNeeded || (outcome == SwapOutcome::Kept && automatic)) {
                swap_forbidden_once_ = true;
                profile_start(ent->id, reason);
            } else if (outcome == SwapOutcome::Kept && askOnSwapFailure) {
                // The old generation still carries the traffic; restarting is the
                // user's call, since it drops every connection.
                if (QMessageBox::question(GetMessageBoxParent(), software_name,
                                          tr("Could not switch to the new server without restarting the tunnel.\n\n"
                                             "Restart the profile now? Current connections will be dropped."))
                    == QMessageBox::Yes) {
                    swap_forbidden_once_ = true;
                    profile_start(ent->id, reason);
                }
            }
        });
    });
}

void MainWindow::profile_stop(bool crash, bool block, bool manual) {
    // A stop the user asked for is the one case where leaving directly is allowed
    // (design 3.5). The stop inside profile_start owns the hold instead and must not
    // lift it here. Before the early return below: after a failed restart there is
    // no running profile, yet the hold is still up, and Stop has to be able to lift
    // it - otherwise the user is offline until the safety timer.
    if (manual && !guard_held_for_restart_) Configs_sys::NetGuard::Release("profile stopped");

    if (running == nullptr) {
        return;
    }
    const auto id = running->id;

    // v2: hot swap — the instance and its slots go with the stop, so there is
    // nothing left for the next build to be compared against, and the next Start
    // begins at generation 1 again.
    lastBuild_.reset();
    stableBuild_ = {};
    config_generation_ = 1;

    // Without a tunnel every connection is direct, so zapret stays useful — but its filter must
    // drop the exclusions for a server that is no longer in use. Re-sync rather than stop.
    runOnUiThread([] { Configs_zapret::ZapretManager::Instance()->SyncWithSettings(); });

    auto profile_stop_stage2 = [=,this] {
        if (testRunner->isTestingCurrent()) {
            bool ok;
            defaultClient->StopTests(&ok);
            if (!ok) MW_show_log("Failed to stop profile tests!");
        }
        if (!crash) {
            bool rpcOK;
            const QString error = defaultClient->Stop(&rpcOK);
            if (rpcOK && !error.isEmpty()) {
                runOnUiThread([=,this] { MessageBoxWarning(tr("Stop return error"), error); });
                return false;
            } else if (!rpcOK) {
                return false;
            }
        }
        if (Configs::dataManager->settingsRepo->spmode_system_proxy) set_system_proxy(false);
        return true;
    };

    if (!mu_stopping.tryLock()) {
        return;
    }

    UpdateConnectionListWithRecreate({});

    // Show a "Disconnecting" spinner immediately; the stop itself can lag.
    runOnUiThread([this] {
        m_profileDisconnecting = true;
        refresh_startstop_button();
    });

    Stats::autoSelectorMonitor->Clear();
    runOnUiThread([this] { refresh_auto_selector_view(); });

    runOnNewThread([=, this] {
        Stats::trafficLooper->loop_enabled = false;
        Stats::connection_lister->suspend = true;
        Stats::trafficLooper->loop_mutex.lock();
        Stats::trafficLooper->UpdateAll();
        Stats::trafficLooper->loop_mutex.unlock();
        // Flush the final per-profile totals (only persisted every few seconds
        // during the session) and the partial minute bucket before going down.
        Stats::trafficLooper->PersistTraffic();
        Stats::trafficStatsManager->Flush();

        // Null until the blocking hop assigns them: runOnUiThread is a no-op before qApp
        // exists, and the teardown must not chase an uninitialized pointer.
        QMessageBox* restartMsgbox = nullptr;
        MessageBoxTimer* restartMsgboxTimer = nullptr;
        runOnUiThread([=, this, &restartMsgbox, &restartMsgboxTimer] {
            restartMsgbox = new QMessageBox(QMessageBox::Question, software_name, tr("If there is no response for a long time, it is recommended to restart the software."),
                             QMessageBox::Yes | QMessageBox::No, this);
            connect(restartMsgbox, &QMessageBox::accepted, this, [=, this] { MW_dialog_message(MwMessage::RestartProgram, {}); });
            restartMsgboxTimer = new MessageBoxTimer(this, restartMsgbox, 5000);
        }, true);

        // do stop. Snapshot the profile: `running` is cleared below and can also
        // be reassigned by a start racing this teardown.
        const auto stopping = running;
        if (stopping != nullptr) {
            MW_show_log(">>>>>>>> " + tr("Stopping profile %1").arg(stopping->outbound->DisplayTypeAndName()));
        }
        if (!profile_stop_stage2()) {
            MW_show_log("<<<<<<<< " + tr("Failed to stop, please restart the program."));
        }

        if (manual) Configs::dataManager->settingsRepo->UpdateStartedId(Configs::NoProfileId);
        running = nullptr;

        runOnUiThread([=, this, &restartMsgboxTimer, &restartMsgbox] {
            if (restartMsgboxTimer != nullptr) {
                restartMsgboxTimer->cancel();
                restartMsgboxTimer->deleteLater();
            }
            if (restartMsgbox != nullptr) restartMsgbox->deleteLater();

            m_profileDisconnecting = false;
            refresh_status();
            refresh_proxy_list({id});

            mu_stopping.unlock();
        }, true);
    }, block);
}

void MainWindow::tunnel_probe_tick() {
    if (running == nullptr || m_profileConnecting || m_profileDisconnecting) return;
    if (Configs::dataManager->settingsRepo->prepare_exit) return;
    if (m_tunnelProbeBusy.exchange(true)) return; // the previous request is still in flight
    const int profileID = running->id;
    runOnNewThread([=, this] {
        QElapsedTimer took;
        took.start();
        // Through the mixed inbound, so it takes the same route as the browser.
        const auto resp = NetworkRequestHelper::HttpGet(Configs::dataManager->settingsRepo->test_latency_url, false, true);
        // Any HTTP answer means the tunnel carried the request there and back.
        const bool ok = resp.status >= 200 && resp.status < 400;
        const qint64 tookMs = took.elapsed();
        runOnUiThread([=, this] {
            m_tunnelProbeBusy = false;
            if (running == nullptr || running->id != profileID) {
                m_tunnelProbeFailures = 0;
                return;
            }
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            if (ok) {
                if (m_tunnelProbeFailures >= 2) {
                    LOG_INFO(QString("tunnel probe passing again after %1 failures (%2 s)")
                                 .arg(m_tunnelProbeFailures)
                                 .arg((nowMs - m_tunnelProbeFailSinceMs) / 1000));
                }
                m_tunnelProbeFailures = 0;
                return;
            }
            if (m_tunnelProbeFailures++ == 0) m_tunnelProbeFailSinceMs = nowMs;
            // One miss is a slow server; two in a row is the tunnel. Then every
            // fifth, so a long outage leaves a trail without a flood.
            if (m_tunnelProbeFailures == 2 || m_tunnelProbeFailures % 5 == 0) {
                LOG_WARN(QString("tunnel probe failing: %1 in a row over %2 s, last: %3 (status %4, %5 ms)")
                             .arg(m_tunnelProbeFailures)
                             .arg((nowMs - m_tunnelProbeFailSinceMs) / 1000)
                             .arg(resp.error.isEmpty() ? QStringLiteral("no answer") : resp.error)
                             .arg(resp.status)
                             .arg(tookMs));
            }
        });
    });
}
