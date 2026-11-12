#include "include/configs/export/MobileBundle.h"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <array>

namespace Configs::Export {
    namespace {
        constexpr int kBundleVersion = 1;
        constexpr int kDefaultAutoUpdateHours = 12;
        const QString kPcIdentityKey = QStringLiteral("pc");

        QJsonObject field(const QString& mode, const QString& value = {}) {
            return QJsonObject{{"mode", mode}, {"value", value}};
        }

        // A resolved value either travels as is or not at all: the phone gets
        // exactly what the PC would have sent, never "use your own default".
        QJsonObject resolvedField(const QString& value) {
            return value.isEmpty() ? field("omit") : field("custom", value);
        }

        QJsonArray pairs(const QList<HeaderPair>& list) {
            QJsonArray out;
            for (const auto& [name, value] : list) out.append(QJsonArray{name, value});
            return out;
        }

        // The persona as the panel sees it. Built from what Resolve() actually
        // puts on the wire, so INHERIT becomes the PC's value, OMIT stays
        // omitted, and an inherited device field the global switch keeps off is
        // omitted too - the phone must not register as a new device.
        QJsonObject identityJson(const QString& key, const QString& name, const ResolvedIdentity& resolved) {
            static const QHash<QByteArray, QString> deviceFields = {
                {"x-hwid", "hwid"},
                {"x-device-os", "os"},
                {"x-ver-os", "osVersion"},
                {"x-device-model", "model"},
            };

            QJsonObject out{{"key", key}, {"name", name}, {"userAgent", resolvedField(resolved.userAgent)}};
            for (const auto& fieldName : deviceFields) out[fieldName] = field("omit");

            QList<HeaderPair> extra;
            for (const auto& [header, value] : resolved.headers) {
                const auto it = deviceFields.constFind(header.toLower());
                if (it != deviceFields.constEnd()) out[it.value()] = resolvedField(QString::fromUtf8(value));
                else extra.append({QString::fromUtf8(header), QString::fromUtf8(value)});
            }
            out["extraHeaders"] = pairs(extra);
            out["urlParams"] = pairs(resolved.urlParams);
            return out;
        }

        int autoUpdateHours(const Group& group) {
            if (!group.auto_update_at.isEmpty()) return 24;
            if (group.auto_update_minutes > 0) return (group.auto_update_minutes + 59) / 60;
            if (group.skip_auto_update) return 0;
            return kDefaultAutoUpdateHours;
        }

        QJsonArray strings(const QList<QString>& values) {
            QJsonArray out;
            for (const auto& v : values) {
                if (!v.trimmed().isEmpty()) out.append(v);
            }
            return out;
        }

        QJsonArray ints(const QList<QString>& values) {
            QJsonArray out;
            for (const auto& v : values) {
                if (!v.trimmed().isEmpty()) out.append(v.trimmed().toInt());
            }
            return out;
        }

        // Only non-default fields are written; the phone's RuleSpec fills in the rest.
        void putList(QJsonObject& obj, const char* key, const QJsonArray& values) {
            if (!values.isEmpty()) obj[key] = values;
        }

        // Why a rule cannot travel because of what it matches on, or empty.
        // Such a rule is dropped whole: without its process condition it would
        // catch every connection.
        QString unsupportedMatch(const RouteRule& rule) {
            const std::array<std::pair<const char*, const QList<QString>*>, 4> phoneless = {{
                {"process_name", &rule.process_name},
                {"process_path", &rule.process_path},
                {"process_path_regex", &rule.process_path_regex},
                {"inbound", &rule.inbound},
            }};
            for (const auto& [name, values] : phoneless) {
                QStringList present;
                for (const auto& v : *values) {
                    if (!v.trimmed().isEmpty()) present << v;
                }
                if (!present.isEmpty()) return QStringLiteral("%1 %2").arg(QLatin1String(name), present.join(", "));
            }
            return {};
        }

        struct Exporter {
            const std::function<std::optional<RuleServer>(int)>& serverById;
            QJsonArray servers;
            QSet<int> exportedServers;
            QStringList skipped;

            // The rule as RuleSpec JSON, or empty with `reason` set.
            QJsonObject ruleJson(const RouteRule& rule, QString& reason) {
                reason = unsupportedMatch(rule);
                if (!reason.isEmpty()) return {};
                if (!rule.override_address.isEmpty() || rule.override_port.toInt() > 0) {
                    reason = QStringLiteral("override_address/override_port: not supported on the phone");
                    return {};
                }

                // The PC encodes block and hijack-dns as outbound ids of a
                // "route" rule; get_rule_json() turns them into actions.
                QString action = rule.action.isEmpty() ? QStringLiteral("route") : rule.action;
                if (action == "bypass") action = "route";
                if (action == "route" && rule.outboundID == -4) action = "hijack-dns";
                static const QSet<QString> phoneActions = {"route", "reject", "hijack-dns", "sniff", "resolve"};
                if (!phoneActions.contains(action)) {
                    reason = QStringLiteral("action %1: not supported on the phone").arg(action);
                    return {};
                }

                QJsonObject obj;
                if (!rule.name.isEmpty()) obj["name"] = rule.name;
                if (!rule.ip_version.isEmpty()) obj["ipVersion"] = rule.ip_version.toInt();
                if (!rule.network.isEmpty()) obj["network"] = QJsonArray{rule.network};
                if (!rule.protocol.isEmpty()) obj["protocol"] = QJsonArray{rule.protocol};
                putList(obj, "domain", strings(rule.domain));
                putList(obj, "domainSuffix", strings(rule.domain_suffix));
                putList(obj, "domainKeyword", strings(rule.domain_keyword));
                putList(obj, "domainRegex", strings(rule.domain_regex));
                putList(obj, "sourceIpCidr", strings(rule.source_ip_cidr));
                if (rule.source_ip_is_private) obj["sourceIpIsPrivate"] = true;
                putList(obj, "ipCidr", strings(rule.ip_cidr));
                if (rule.ip_is_private) obj["ipIsPrivate"] = true;
                putList(obj, "sourcePort", ints(rule.source_port));
                putList(obj, "sourcePortRange", strings(rule.source_port_range));
                putList(obj, "port", ints(rule.port));
                putList(obj, "portRange", strings(rule.port_range));
                putList(obj, "ruleSet", strings(rule.rule_set));
                putList(obj, "wifiSsid", strings(rule.wifi_ssid));
                putList(obj, "wifiBssid", strings(rule.wifi_bssid));
                if (rule.invert) obj["invert"] = true;
                obj["action"] = action;

                if (action == "reject" && !rule.rejectMethod.isEmpty()) obj["rejectMethod"] = rule.rejectMethod;
                if (action == "sniff") putList(obj, "sniffers", strings(rule.sniffers));
                if (action == "resolve" && !rule.strategy.isEmpty()) obj["strategy"] = rule.strategy;
                if (action != "route") return obj;

                const QString outbound = outboundOf(rule.outboundID, reason);
                if (outbound.isEmpty()) return {};
                obj["outbound"] = outbound;
                return obj;
            }

            QString outboundOf(int id, QString& reason) {
                if (id == proxyID) return QStringLiteral("proxy");
                // Zapret goes out directly on the PC too; it only deforms packets.
                if (isDirectLikeOutbound(id)) return QStringLiteral("direct");
                if (id == blockID) return QStringLiteral("block");
                if (id < 0) {
                    reason = QStringLiteral("outbound %1: not available on the phone").arg(outboundIDToString(id));
                    return {};
                }

                const auto server = serverById(id);
                if (!server.has_value()) {
                    reason = QStringLiteral("outbound #%1: the profile no longer exists").arg(id);
                    return {};
                }
                static const QSet<QString> linkless = {"chain", "autoselector", "custom", "extracore"};
                if (linkless.contains(server->type) || server->link.isEmpty()) {
                    reason = QStringLiteral("outbound \"%1\": %2 cannot be exported as a link")
                                 .arg(server->name, server->type.isEmpty() ? QStringLiteral("profile") : server->type);
                    return {};
                }

                const QString key = QStringLiteral("s%1").arg(id);
                if (!exportedServers.contains(id)) {
                    exportedServers.insert(id);
                    servers.append(QJsonObject{{"key", key}, {"name", server->name}, {"link", server->link}});
                }
                return QStringLiteral("server:") + key;
            }

            std::optional<QJsonObject> routeJson(const RouteProfile& profile, bool active) {
                if (profile.isRaw) {
                    skipped << QStringLiteral("Route profile \"%1\": raw profiles cannot be exported").arg(profile.name);
                    return std::nullopt;
                }
                QJsonArray rules;
                QJsonArray profileSkipped;
                for (const auto& rule : profile.Rules) {
                    if (rule == nullptr) continue;
                    QString reason;
                    const auto obj = ruleJson(*rule, reason);
                    if (!obj.isEmpty()) {
                        rules.append(obj);
                        continue;
                    }
                    const QString line = rule->name.isEmpty() ? reason : rule->name + QStringLiteral(": ") + reason;
                    profileSkipped.append(line);
                    skipped << QStringLiteral("Route profile \"%1\": %2").arg(profile.name, line);
                }

                // The phone's fallback is proxy or direct. Zapret already exits
                // directly on the PC; anything else (block, warp-bypass, a server)
                // falls back to proxy there, and the report says so.
                const int fallback = profile.defaultOutboundID;
                const bool directFinal = isDirectLikeOutbound(fallback);
                if (!directFinal && fallback != proxyID) {
                    const QString name = fallback < 0 ? outboundIDToString(fallback) : QStringLiteral("#%1").arg(fallback);
                    const QString line = QStringLiteral("final %1: not available on the phone, proxy is used instead").arg(name);
                    profileSkipped.append(line);
                    skipped << QStringLiteral("Route profile \"%1\": %2").arg(profile.name, line);
                }
                return QJsonObject{
                    {"name", profile.name},
                    {"final", directFinal ? QStringLiteral("direct") : QStringLiteral("proxy")},
                    {"rules", rules},
                    {"skipped", profileSkipped},
                    {"active", active},
                };
            }
        };

        QJsonObject checkJson(const ServiceCheck& check) {
            QJsonArray rules;
            for (const auto& rule : check.rules) {
                rules.append(QJsonObject{{"match", rule.match}, {"value", rule.value}, {"header", rule.header}, {"verdict", rule.verdict}});
            }
            return QJsonObject{
                {"name", check.name},
                {"url", check.url},
                {"method", check.method.isEmpty() ? QStringLiteral("GET") : check.method},
                {"headers", pairs(check.headers)},
                {"body", check.body},
                {"rules", rules},
                {"defaultVerdict", check.default_verdict},
                {"timeoutMs", check.timeout_ms},
                {"authSapisid", check.auth_sapisid},
                {"authOrigin", check.auth_origin},
            };
        }

        quint32 crc32(const QByteArray& data) {
            static const auto table = [] {
                std::array<quint32, 256> t{};
                for (quint32 i = 0; i < 256; ++i) {
                    quint32 c = i;
                    for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                    t[i] = c;
                }
                return t;
            }();
            quint32 crc = 0xFFFFFFFFu;
            for (const char ch : data) crc = table[(crc ^ quint8(ch)) & 0xFF] ^ (crc >> 8);
            return crc ^ 0xFFFFFFFFu;
        }

        void appendLittleEndian(QByteArray& out, quint32 v) {
            for (int i = 0; i < 4; ++i) out.append(char((v >> (8 * i)) & 0xFF));
        }
    } // namespace

    MobileBundleResult BuildMobileBundle(const QList<std::shared_ptr<Group>>& groups,
                                         const std::function<std::shared_ptr<SubIdentity>(int)>& identityById,
                                         const IdentityDefaults& defaults, bool sendDeviceHeaders,
                                         const QList<std::shared_ptr<RouteProfile>>& routes,
                                         const std::function<std::optional<RuleServer>(int)>& serverById,
                                         const QList<ServiceCheck>& checks, int activeRouteId,
                                         int poolGroupId) {
        IdentityDefaults effective = defaults;
        effective.sendDeviceHeaders = sendDeviceHeaders;

        QJsonArray identities;
        QSet<QString> exportedIdentities;
        QJsonArray subscriptions;
        for (const auto& group : groups) {
            if (group == nullptr || group->archive || group->url.trimmed().isEmpty()) continue;
            if (poolGroupId >= 0 && group->id == poolGroupId) continue;

            // Same fallback as GroupUpdater: a missing identity means the global one.
            const auto identity = group->identity_id < 0 ? nullptr : identityById(group->identity_id);
            const QString key = identity != nullptr ? QStringLiteral("i%1").arg(identity->id) : kPcIdentityKey;
            if (!exportedIdentities.contains(key)) {
                exportedIdentities.insert(key);
                identities.append(identity != nullptr
                                      ? identityJson(key, identity->name, identity->Resolve(effective))
                                      : identityJson(key, QStringLiteral("ПК: глобальные настройки"),
                                                     SubIdentity::ResolveDefaults(effective)));
            }
            subscriptions.append(QJsonObject{
                {"name", group->name},
                {"url", group->url},
                {"identity", key},
                {"autoUpdateHours", autoUpdateHours(*group)},
            });
        }

        Exporter exporter{serverById, {}, {}, {}};
        QJsonArray routeProfiles;
        for (const auto& route : routes) {
            if (route == nullptr) continue;
            if (const auto obj = exporter.routeJson(*route, route->id == activeRouteId)) routeProfiles.append(*obj);
        }

        QJsonArray serviceChecks;
        for (const auto& check : checks) serviceChecks.append(checkJson(check));

        MobileBundleResult result;
        result.bundle = QJsonObject{
            {"version", kBundleVersion},
            {"exportedAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
            {"identities", identities},
            {"subscriptions", subscriptions},
            {"servers", exporter.servers},
            {"routeProfiles", routeProfiles},
            {"serviceChecks", serviceChecks},
            {"autoModes", QJsonArray{}},
        };
        result.skipped = exporter.skipped;
        return result;
    }

    QByteArray Gzip(const QByteArray& data) {
        // qCompress: 4-byte big-endian length, then a zlib stream - 2-byte
        // header, raw deflate, 4-byte Adler-32. Only the deflate body is kept.
        const QByteArray zlib = qCompress(data, 9);
        const QByteArray deflate = zlib.mid(4 + 2, zlib.size() - 4 - 2 - 4);

        QByteArray out;
        out.reserve(deflate.size() + 18);
        // ID1 ID2 CM=deflate FLG=0 MTIME=0 XFL=2 (max compression) OS=255 (unknown)
        out.append(QByteArray::fromHex("1f8b08000000000002ff"));
        out.append(deflate);
        appendLittleEndian(out, crc32(data));
        appendLittleEndian(out, quint32(data.size()));
        return out;
    }

    QString EncodeDeepLink(const QJsonObject& bundle) {
        const QByteArray json = QJsonDocument(bundle).toJson(QJsonDocument::Compact);
        const QByteArray encoded =
            Gzip(json).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        return QStringLiteral("phantom://bundle/") + QString::fromLatin1(encoded);
    }
} // namespace Configs::Export
