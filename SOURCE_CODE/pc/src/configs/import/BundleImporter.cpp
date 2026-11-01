// The phone-to-PC direction of the bundle. See BundleImporter.h.

#include "include/configs/import/BundleImporter.h"

#include "include/configs/sub/GroupUpdater.hpp"
#include "include/database/DatabaseManager.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/RoutesRepo.h"
#include "include/database/ServiceChecksRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/SubIdentitiesRepo.h"
#include "include/database/entities/Group.h"
#include "include/database/entities/Profile.h"
#include "include/database/entities/RouteProfile.h"
#include "include/database/entities/ServiceCheck.h"
#include "include/database/entities/SubIdentity.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonValue>
#include <QSet>

namespace Configs::Import {
    namespace {
        constexpr int kBundleVersion = 1;
        // Where servers that a route rule points at land when the bundle brings
        // them along: they belong to no subscription, and dropping them into a
        // random one would be worse than a group of their own.
        const QString kServerGroupName = QStringLiteral("Phone servers");

        QStringList strings(const QJsonValue& value) {
            QStringList out;
            for (const auto& entry : value.toArray()) {
                const auto text = entry.toVariant().toString();
                if (!text.isEmpty()) out << text;
            }
            return out;
        }

        QStringList intsAsStrings(const QJsonValue& value) {
            QStringList out;
            for (const auto& entry : value.toArray()) {
                if (entry.isDouble()) out << QString::number(entry.toInt());
            }
            return out;
        }

        QList<HeaderPair> pairs(const QJsonValue& value) {
            QList<HeaderPair> out;
            for (const auto& entry : value.toArray()) {
                const auto pair = entry.toArray();
                if (pair.size() != 2) continue;
                out.append({pair.at(0).toString(), pair.at(1).toString()});
            }
            return out;
        }

        // The bundle writes the three modes in lowercase (spec 3.2); the desktop
        // enum is the same three states.
        FieldMode fieldMode(const QJsonObject& field) {
            const auto mode = field.value("mode").toString(QStringLiteral("omit"));
            if (mode == QLatin1String("inherit")) return FieldMode::Inherit;
            if (mode == QLatin1String("custom")) return FieldMode::Custom;
            return FieldMode::Omit;
        }

        IdentityField identityField(const QJsonValue& value) {
            const auto object = value.toObject();
            IdentityField field;
            field.mode = fieldMode(object);
            if (field.mode == FieldMode::Custom) field.value = object.value("value").toString();
            return field;
        }

        // A group a bundle's servers can live in, created on first use.
        int serverGroupID() {
            for (const int gid : dataManager->groupsRepo->GetAllGroupIds()) {
                const auto group = dataManager->groupsRepo->GetGroup(gid);
                if (group != nullptr && group->name == kServerGroupName) return gid;
            }
            auto group = GroupsRepo::NewGroup();
            group->name = kServerGroupName;
            if (!dataManager->groupsRepo->AddGroup(group)) return -1;
            return group->id;
        }

        int findSubscriptionByUrl(const QString& url) {
            if (url.isEmpty()) return -1;
            for (const int gid : dataManager->groupsRepo->GetAllGroupIds()) {
                const auto group = dataManager->groupsRepo->GetGroup(gid);
                // The pool and the archive groups have no URL of their own, so a
                // URL match can only be a subscription.
                if (group != nullptr && !group->url.isEmpty() && group->url == url) return gid;
            }
            return -1;
        }

        int findIdentityByName(const QString& name) {
            for (const int id : dataManager->subIdentitiesRepo->GetAllIdentityIds()) {
                const auto identity = dataManager->subIdentitiesRepo->GetIdentity(id);
                if (identity != nullptr && identity->name == name) return id;
            }
            return -1;
        }

        // One bundle rule in the desktop's own shape.
        //
        // The two formats describe the same sing-box rule, but the bundle's rules
        // are the phone's: an app package is something the desktop has no
        // equivalent for, and an outbound may name a server by bundle key. A rule
        // that cannot be expressed here is skipped and said so, rather than
        // imported as something that matches everything.
        std::shared_ptr<RouteRule> ruleFromBundle(const QJsonObject& source,
                                                  const QHash<QString, int>& serverIDs,
                                                  BundleReport& report) {
            if (!source.value("packageName").toArray().isEmpty() ||
                !source.value("package_name").toArray().isEmpty()) {
                report.warnings << QObject::tr("A rule matching an app package was skipped: the "
                                               "desktop has no per-app routing.");
                ++report.rulesSkipped;
                return nullptr;
            }

            auto rule = std::make_shared<RouteRule>();
            rule->name = source.value("name").toString();
            // Always `custom`: the simple presets are a desktop editing
            // convenience, and a rule built from one would hide half its fields.
            rule->type = custom;

            if (source.value("ipVersion").isDouble())
                rule->ip_version = QString::number(source.value("ipVersion").toInt());
            // The desktop stores one network per rule, so a phone rule naming
            // several keeps the first and says so - dropping the rule would lose a
            // decision, and silently keeping one would decide less than asked.
            const auto networks = strings(source.value("network"));
            if (!networks.isEmpty()) rule->network = networks.first();
            if (networks.size() > 1) {
                report.warnings << QObject::tr("A rule matched several networks; only %1 was kept, "
                                               "because the desktop stores one per rule.")
                                       .arg(networks.first());
            }
            const auto protocols = strings(source.value("protocol"));
            if (!protocols.isEmpty()) rule->protocol = protocols.first();

            rule->domain = strings(source.value("domain"));
            rule->domain_suffix = strings(source.value("domainSuffix"));
            rule->domain_keyword = strings(source.value("domainKeyword"));
            rule->domain_regex = strings(source.value("domainRegex"));
            rule->source_ip_cidr = strings(source.value("sourceIpCidr"));
            rule->source_ip_is_private = source.value("sourceIpIsPrivate").toBool();
            rule->ip_cidr = strings(source.value("ipCidr"));
            rule->ip_is_private = source.value("ipIsPrivate").toBool();
            rule->source_port = intsAsStrings(source.value("sourcePort"));
            rule->source_port_range = strings(source.value("sourcePortRange"));
            rule->port = intsAsStrings(source.value("port"));
            rule->port_range = strings(source.value("portRange"));
            rule->rule_set = strings(source.value("ruleSet"));
            rule->wifi_ssid = strings(source.value("wifiSsid"));
            rule->wifi_bssid = strings(source.value("wifiBssid"));
            rule->invert = source.value("invert").toBool();
            rule->action = source.value("action").toString(QStringLiteral("route"));
            rule->rejectMethod = source.value("rejectMethod").toString();
            rule->sniffers = strings(source.value("sniffers"));
            rule->strategy = source.value("strategy").toString();

            const auto outbound = source.value("outbound").toString(QStringLiteral("proxy"));
            if (outbound == QLatin1String("proxy")) {
                rule->outboundID = proxyID;
            } else if (outbound == QLatin1String("direct")) {
                rule->outboundID = directID;
            } else if (outbound == QLatin1String("block")) {
                rule->outboundID = blockID;
            } else if (outbound.startsWith(QLatin1String("server:"))) {
                const auto key = outbound.mid(7);
                if (!serverIDs.contains(key)) {
                    report.warnings << QObject::tr("A rule pointed at a server the bundle did not "
                                                   "carry (%1), so the rule was skipped.").arg(key);
                    ++report.rulesSkipped;
                    return nullptr;
                }
                rule->outboundID = serverIDs.value(key);
            } else {
                // A token this side has no meaning for (`warp-bypass` is PC-only,
                // a phone-only name is unknown here): failing closed to the proxy
                // would silently reroute traffic, so the rule goes.
                report.warnings << QObject::tr("A rule used an outbound this build does not know "
                                               "(%1), so the rule was skipped.").arg(outbound);
                ++report.rulesSkipped;
                return nullptr;
            }

            // A rule that matches nothing decides nothing, and sing-box takes the
            // first rule: importing one would swallow every rule below it.
            if (rule->isEmpty()) {
                ++report.rulesSkipped;
                return nullptr;
            }
            return rule;
        }

        void applyIdentityFields(const QJsonObject& source, const std::shared_ptr<SubIdentity>& identity) {
            identity->name = source.value("name").toString(identity->name);
            identity->user_agent = identityField(source.value("userAgent"));
            identity->hwid = identityField(source.value("hwid"));
            identity->os = identityField(source.value("os"));
            identity->os_version = identityField(source.value("osVersion"));
            identity->model = identityField(source.value("model"));
            identity->extra_headers = pairs(source.value("extraHeaders"));
            identity->url_params = pairs(source.value("urlParams"));
            // A persona that came from the phone was not chosen from a preset.
            identity->preset.clear();
        }

        void applyCheck(const QJsonObject& source, const std::shared_ptr<ServiceCheck>& check) {
            check->name = source.value("name").toString(check->name);
            check->url = source.value("url").toString(check->url);
            check->method = source.value("method").toString(QStringLiteral("GET"));
            check->headers = pairs(source.value("headers"));
            check->body = source.value("body").toString();
            check->default_verdict = source.value("defaultVerdict").toString(Verdict::Unknown);
            if (source.value("timeoutMs").isDouble() && source.value("timeoutMs").toInt() > 0)
                check->timeout_ms = source.value("timeoutMs").toInt();
            check->auth_sapisid = source.value("authSapisid").toString();
            check->auth_origin = source.value("authOrigin").toString();

            QList<CheckRule> rules;
            for (const auto& entry : source.value("rules").toArray()) {
                const auto object = entry.toObject();
                CheckRule rule;
                rule.match = object.value("match").toString();
                rule.value = object.value("value").toString();
                rule.header = object.value("header").toString();
                rule.verdict = object.value("verdict").toString(Verdict::Unknown);
                if (rule.match.isEmpty()) continue;
                rules.append(rule);
            }
            check->rules = rules;
        }
    } // namespace

    QString BundleReport::Summary() const {
        if (!ok) return error;
        QStringList parts;
        if (subscriptionsAdded > 0 || subscriptionsUpdated > 0)
            parts << QObject::tr("subscriptions: %1 added, %2 updated")
                         .arg(subscriptionsAdded)
                         .arg(subscriptionsUpdated);
        if (identitiesAdded > 0) parts << QObject::tr("identities: %1").arg(identitiesAdded);
        if (serversAdded > 0) parts << QObject::tr("servers: %1").arg(serversAdded);
        if (serversAlreadyThere > 0)
            parts << QObject::tr("servers already present: %1").arg(serversAlreadyThere);
        if (routesAdded > 0 || routesUpdated > 0)
            parts << QObject::tr("route profiles: %1 added, %2 updated")
                         .arg(routesAdded)
                         .arg(routesUpdated);
        if (checksAdded > 0 || checksUpdated > 0)
            parts << QObject::tr("service checks: %1 added, %2 updated")
                         .arg(checksAdded)
                         .arg(checksUpdated);
        if (parts.isEmpty()) return QObject::tr("Nothing needed importing — everything already matches.");
        return parts.join(QStringLiteral("; "));
    }

    BundleReport ImportBundle(const QJsonObject& bundle) {
        BundleReport report;

        const auto version = bundle.value("version").toInt(0);
        if (version <= 0) {
            report.ok = false;
            report.error = QObject::tr("That is not a PHANTOM bundle: it has no version.");
            return report;
        }
        if (version > kBundleVersion) {
            report.ok = false;
            report.error = QObject::tr("The bundle is newer than this build (version %1, this build "
                                       "reads %2). Update PHANTOM on this machine.")
                               .arg(version)
                               .arg(kBundleVersion);
            return report;
        }

        // 1. Identities. Their keys are internal to the bundle; the mapping is
        // what a subscription below refers to.
        QHash<QString, int> identityIDs;
        for (const auto& entry : bundle.value("identities").toArray()) {
            const auto source = entry.toObject();
            const auto key = source.value("key").toString();
            const auto name = source.value("name").toString();
            if (key.isEmpty() || name.isEmpty()) continue;

            const int existing = findIdentityByName(name);
            if (existing >= 0) {
                auto identity = dataManager->subIdentitiesRepo->GetIdentity(existing);
                if (identity != nullptr) {
                    applyIdentityFields(source, identity);
                    dataManager->subIdentitiesRepo->Save(identity);
                }
                identityIDs.insert(key, existing);
                continue;
            }

            auto identity = SubIdentitiesRepo::NewIdentity();
            applyIdentityFields(source, identity);
            if (!dataManager->subIdentitiesRepo->AddIdentity(identity)) {
                report.warnings << QObject::tr("An identity could not be added (%1).").arg(name);
                continue;
            }
            identityIDs.insert(key, identity->id);
            ++report.identitiesAdded;
        }

        // 2. Subscriptions, matched by URL — the one field that identifies a
        // subscription rather than describing it. Its servers are not carried by
        // the bundle: they come from the provider, here as there.
        for (const auto& entry : bundle.value("subscriptions").toArray()) {
            const auto source = entry.toObject();
            const auto url = source.value("url").toString();
            const auto name = source.value("name").toString();
            if (url.isEmpty()) continue;

            const int hours = source.value("autoUpdateHours").toInt(0);
            const int identityID = identityIDs.value(source.value("identity").toString(), -1);

            const int existing = findSubscriptionByUrl(url);
            if (existing >= 0) {
                auto group = dataManager->groupsRepo->GetGroup(existing);
                if (group == nullptr) continue;
                bool changed = false;
                if (!name.isEmpty() && group->name != name) {
                    group->name = name;
                    changed = true;
                }
                if (identityID >= 0 && group->identity_id != identityID) {
                    group->identity_id = identityID;
                    changed = true;
                }
                if (hours > 0 && group->auto_update_minutes != hours * 60) {
                    group->auto_update_minutes = hours * 60;
                    changed = true;
                }
                if (changed) {
                    dataManager->groupsRepo->Save(group);
                    ++report.subscriptionsUpdated;
                }
                continue;
            }

            auto group = GroupsRepo::NewGroup();
            group->name = name.isEmpty() ? url : name;
            group->url = url;
            group->identity_id = identityID;
            if (hours > 0) group->auto_update_minutes = hours * 60;
            // Nothing is fetched here: a sync moves configuration, and pulling
            // every subscription would turn one click into a long download on a
            // connection the user may not have chosen to spend.
            if (!dataManager->groupsRepo->AddGroup(group)) {
                report.warnings << QObject::tr("A subscription could not be added (%1).").arg(group->name);
                continue;
            }
            ++report.subscriptionsAdded;
        }

        // 3. Servers a rule points at. The bundle names them by key, so the rules
        // below can be rewritten to the ids they were given here.
        QHash<QString, int> serverIDs;
        int serverGroup = -1;
        for (const auto& entry : bundle.value("servers").toArray()) {
            const auto source = entry.toObject();
            const auto key = source.value("key").toString();
            const auto name = source.value("name").toString();
            const auto link = source.value("link").toString();
            if (key.isEmpty() || link.isEmpty()) continue;

            if (serverGroup < 0) serverGroup = serverGroupID();
            if (serverGroup < 0) {
                report.warnings << QObject::tr("The servers from the bundle had nowhere to go.");
                break;
            }

            // The same link parser the subscription updater uses, so a link that
            // works in a subscription works here.
            Subscription::RawUpdater parser;
            parser.silent = true;
            parser.update(link);
            if (parser.updated_order.isEmpty()) {
                report.warnings << QObject::tr("A server could not be read (%1).").arg(name);
                continue;
            }

            const auto existingGroup = dataManager->groupsRepo->GetGroup(serverGroup);
            QSet<QString> present;
            if (existingGroup != nullptr) {
                for (const int id : existingGroup->Profiles()) {
                    const auto profile = dataManager->profilesRepo->GetProfile(id);
                    if (profile != nullptr) present.insert(ProfileFilter::IdentityKey(profile));
                }
            }

            // A link is not always one server: subscription-style links and
            // base64 server lists expand to several profiles. The whole
            // expansion is imported, and the bundle's key maps to the first
            // profile that landed (or the first one already present), so the
            // rules below keep pointing at a real id either way. Taking only
            // the first, as this used to, silently dropped the rest.
            bool keyMapped = false;
            bool nameApplied = false;
            for (const auto& profile : parser.updated_order) {
                if (profile == nullptr) continue;
                if (!nameApplied && !name.isEmpty()) {
                    profile->outbound->name = name;
                    nameApplied = true;
                }
                if (present.contains(ProfileFilter::IdentityKey(profile))) {
                    if (!keyMapped) {
                        ++report.serversAlreadyThere;
                        // Still mapped, so the rules that point at it keep working.
                        for (const int id : existingGroup->Profiles()) {
                            const auto existing = dataManager->profilesRepo->GetProfile(id);
                            if (existing != nullptr &&
                                ProfileFilter::IdentityKey(existing) == ProfileFilter::IdentityKey(profile)) {
                                serverIDs.insert(key, id);
                                break;
                            }
                        }
                        keyMapped = true;
                    }
                    continue;
                }

                auto added = profile;
                if (!dataManager->profilesRepo->AddProfile(added, serverGroup)) {
                    report.warnings << QObject::tr("A server could not be added (%1).").arg(name);
                    continue;
                }
                if (!keyMapped) {
                    serverIDs.insert(key, added->id);
                    keyMapped = true;
                }
                ++report.serversAdded;
            }
        }

        // 4. Route profiles, matched by name.
        for (const auto& entry : bundle.value("routeProfiles").toArray()) {
            const auto source = entry.toObject();
            const auto name = source.value("name").toString();
            if (name.isEmpty()) continue;

            int existingID = -1;
            for (const int id : dataManager->routesRepo->GetAllRouteProfileIds()) {
                const auto profile = dataManager->routesRepo->GetRouteProfile(id);
                if (profile != nullptr && profile->name == name) {
                    existingID = id;
                    break;
                }
            }

            QList<std::shared_ptr<RouteRule>> rules;
            for (const auto& ruleEntry : source.value("rules").toArray()) {
                if (auto rule = ruleFromBundle(ruleEntry.toObject(), serverIDs, report))
                    rules.append(rule);
            }

            const auto finalOutbound = source.value("final").toString(QStringLiteral("proxy"));
            const int defaultOutbound = finalOutbound == QLatin1String("direct") ? directID
                                       : finalOutbound == QLatin1String("block") ? blockID
                                                                                : proxyID;

            if (existingID >= 0) {
                const auto profile = dataManager->routesRepo->GetRouteProfile(existingID);
                if (profile == nullptr) continue;
                // Replaced rather than merged: a route profile is one decision
                // table, and a half-old, half-new table decides nothing the user
                // asked for.
                profile->Rules = rules;
                profile->defaultOutboundID = defaultOutbound;
                if (dataManager->routesRepo->Save(profile)) ++report.routesUpdated;
            } else {
                auto profile = RoutesRepo::NewRouteProfile();
                profile->name = name;
                profile->Rules = rules;
                profile->defaultOutboundID = defaultOutbound;
                if (!dataManager->routesRepo->AddRouteProfile(profile)) {
                    report.warnings << QObject::tr("A route profile could not be added (%1).").arg(name);
                    continue;
                }
                ++report.routesAdded;
            }

            // `active` names the profile the sending device runs. Applied only if
            // this side has not been told otherwise since — the same rule the
            // phone's importer uses: a bundle never silently re-routes a device
            // that already chose.
            if (source.value("active").toBool()) {
                int profileID = existingID;
                if (profileID < 0) {
                    for (const int id : dataManager->routesRepo->GetAllRouteProfileIds()) {
                        const auto profile = dataManager->routesRepo->GetRouteProfile(id);
                        if (profile != nullptr && profile->name == name) profileID = id;
                    }
                }
                if (profileID >= 0 && dataManager->settingsRepo->current_route_id != profileID) {
                    dataManager->settingsRepo->current_route_id = profileID;
                    dataManager->settingsRepo->Save();
                    report.activeRouteChanged = true;
                }
            }
        }

        // 5. Service checks, matched by name — as on the phone, because a check's
        // name is what a test plan refers to.
        for (const auto& entry : bundle.value("serviceChecks").toArray()) {
            const auto source = entry.toObject();
            const auto name = source.value("name").toString();
            if (name.isEmpty()) continue;

            int existingID = -1;
            for (const int id : dataManager->serviceChecksRepo->GetAllCheckIds()) {
                const auto check = dataManager->serviceChecksRepo->GetCheck(id);
                if (check != nullptr && check->name == name) {
                    existingID = id;
                    break;
                }
            }

            if (existingID >= 0) {
                const auto check = dataManager->serviceChecksRepo->GetCheck(existingID);
                if (check == nullptr) continue;
                applyCheck(source, check);
                if (dataManager->serviceChecksRepo->Save(check)) ++report.checksUpdated;
            } else {
                auto check = ServiceChecksRepo::NewCheck();
                applyCheck(source, check);
                if (!dataManager->serviceChecksRepo->AddCheck(check)) {
                    report.warnings << QObject::tr("A service check could not be added (%1).").arg(name);
                    continue;
                }
                ++report.checksAdded;
            }
        }

        return report;
    }
} // namespace Configs::Import
