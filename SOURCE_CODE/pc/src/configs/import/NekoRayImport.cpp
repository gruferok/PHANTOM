#include "include/configs/import/NekoRayImport.h"

#include "include/database/RoutesRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/entities/RouteProfile.h"
#include "include/database/entities/RouteRule.h"
#include "include/global/Configs.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace Configs {
    namespace {
        // NekoRay keeps its application settings in groups/nekobox.json and its
        // routing settings in route_profiles/Default - neither name says what it
        // holds, which is why they are spelled out here.
        constexpr auto kSettingsFile = "groups/nekobox.json";
        constexpr auto kRoutingSettingsFile = "route_profiles/Default";

        QJsonObject readJsonObject(const QString& path, QString* error) {
            QFile file(path);
            if (!file.exists()) return {};
            if (!file.open(QIODevice::ReadOnly)) {
                if (error != nullptr) *error = QObject::tr("Cannot read %1").arg(path);
                return {};
            }
            const auto contents = file.readAll();
            file.close();

            QJsonParseError parseError{};
            const auto doc = QJsonDocument::fromJson(contents, &parseError);
            if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
                if (error != nullptr) {
                    *error = QObject::tr("%1 is not valid JSON: %2").arg(path, parseError.errorString());
                }
                return {};
            }
            return doc.object();
        }

        QStringList jsonToStringList(const QJsonValue& value) {
            QStringList out;
            for (const auto entry : value.toArray()) out << entry.toString();
            return out;
        }

        // NekoRay's stored rule is its own internal shape, not a sing-box rule,
        // so PHANTOM's sing-box parser cannot read it. The field names line up
        // almost one to one though - both descend from the same code - and the
        // one real difference is `actionType` where PHANTOM says `action`.
        std::shared_ptr<RouteRule> ruleFromNekoRay(const QJsonObject& source) {
            auto rule = std::make_shared<RouteRule>();

            rule->name = source["name"].toString();
            // The rule-type enum is shared ancestry and its later additions were
            // appended, so old indices still mean the same thing. A value from
            // outside the range is another matter: it would render as a rule
            // nobody wrote, so it falls back to `custom`.
            const int type = source["type"].toInt(custom);
            rule->type = (type >= custom && type <= simpleProcessPathWarpBypass) ? type : custom;
            rule->ip_version = source["ip_version"].toString();
            rule->network = source["network"].toString();
            rule->protocol = source["protocol"].toString();
            rule->invert = source["invert"].toBool(false);
            rule->outboundID = source["outboundID"].toInt(rule->outboundID);
            rule->ip_is_private = source["ip_is_private"].toBool(false);
            rule->source_ip_is_private = source["source_ip_is_private"].toBool(false);
            rule->rejectMethod = source["rejectMethod"].toString();
            rule->no_drop = source["noDrop"].toBool(false);
            rule->override_address = source["override_address"].toString();
            rule->strategy = source["strategy"].toString();
            rule->sniffOverrideDest = source["sniffOverrideDest"].toBool(false);

            const QString actionType = source["actionType"].toString();
            if (!actionType.isEmpty()) rule->action = actionType;

            // NekoRay stores the port override as a number, PHANTOM as text.
            if (const int port = source["override_port"].toInt(0); port > 0) {
                rule->override_port = QString::number(port);
            }

            for (const auto& [key, target] : std::initializer_list<std::pair<const char*, QList<QString>*>>{
                     {"inbound", &rule->inbound},
                     {"domain", &rule->domain},
                     {"domain_suffix", &rule->domain_suffix},
                     {"domain_keyword", &rule->domain_keyword},
                     {"domain_regex", &rule->domain_regex},
                     {"source_ip_cidr", &rule->source_ip_cidr},
                     {"ip_cidr", &rule->ip_cidr},
                     {"source_port", &rule->source_port},
                     {"source_port_range", &rule->source_port_range},
                     {"port", &rule->port},
                     {"port_range", &rule->port_range},
                     {"process_name", &rule->process_name},
                     {"process_path", &rule->process_path},
                     {"process_path_regex", &rule->process_path_regex},
                     {"wifi_ssid", &rule->wifi_ssid},
                     {"wifi_bssid", &rule->wifi_bssid},
                     {"rule_set", &rule->rule_set},
                 }) {
                if (source.contains(QLatin1String(key))) *target = jsonToStringList(source[QLatin1String(key)]);
            }

            return rule;
        }

        bool importRouteProfile(const QString& path, const QString& fileName, NekoRayImportResult& result) {
            QString error;
            const auto source = readJsonObject(path, &error);
            if (!error.isEmpty()) {
                result.notes << error;
                return false;
            }
            if (source.isEmpty() || !source.contains("rules")) return false;

            auto profile = std::make_shared<RouteProfile>();
            profile->name = source["name"].toString();
            if (profile->name.isEmpty()) profile->name = fileName;
            // Imported alongside a profile of PHANTOM's own, so the origin has to
            // be visible in the list or the two are indistinguishable.
            profile->name += QObject::tr(" (from NekoRay)");

            for (const auto entry : source["rules"].toArray()) {
                if (!entry.isObject()) continue;
                profile->Rules.append(ruleFromNekoRay(entry.toObject()));
            }
            if (profile->Rules.isEmpty()) return false;

            return dataManager->routesRepo->AddRouteProfile(profile);
        }
    } // namespace

    NekoRayImportResult ImportNekoRayConfig(const QString& configDir, bool importSettings,
                                            bool importRouteProfiles) {
        NekoRayImportResult result;

        const QDir dir(configDir);
        if (!dir.exists()) {
            result.error = QObject::tr("Folder %1 does not exist.").arg(configDir);
            return result;
        }
        if (!dir.exists("groups") && !dir.exists("route_profiles")) {
            result.error = QObject::tr(
                "%1 does not look like a NekoRay configuration folder: it has no groups/ or "
                "route_profiles/ inside.").arg(configDir);
            return result;
        }

        if (importSettings) {
            QStringList unknown;
            // Application settings and routing settings live in two files and
            // both map onto the same settings table.
            for (const auto* relative : {kSettingsFile, kRoutingSettingsFile}) {
                QString error;
                const auto source = readJsonObject(dir.filePath(QLatin1String(relative)), &error);
                if (!error.isEmpty()) {
                    result.notes << error;
                    continue;
                }
                if (source.isEmpty()) continue;
                result.settingsChanged += dataManager->settingsRepo->ImportLegacyKeys(source, &unknown);
            }
            if (!unknown.isEmpty()) {
                result.notes << QObject::tr("Settings PHANTOM no longer has, left alone: %1")
                                    .arg(unknown.join(", "));
            }
        }

        if (importRouteProfiles) {
            const auto entries = QDir(dir.filePath("route_profiles"))
                                     .entryInfoList(QDir::Files, QDir::Name);
            for (const auto& entry : entries) {
                // route_profiles/Default is the routing *settings* file, not a
                // profile; it was already handled above.
                if (entry.fileName() == QLatin1String("Default")) continue;
                if (importRouteProfile(entry.absoluteFilePath(), entry.baseName(), result)) {
                    ++result.routeProfilesAdded;
                }
            }
        }

        result.notes << QObject::tr(
            "Servers and subscriptions were not imported: NekoRay stores them in its own outbound "
            "format. Export them as share links in NekoRay and paste them into PHANTOM.");
        return result;
    }
} // namespace Configs
