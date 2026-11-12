#include "include/database/entities/Profile.h"
#include "include/global/HTTPRequestHelper.hpp"

#include "include/configs/sub/GroupUpdater.hpp"
#include "include/configs/sub/JsonScan.h"
#include "include/configs/sub/clash.hpp"

#include <QInputDialog>
#include <QUrlQuery>
#include <QJsonDocument>
#include <QHash>

#include "include/configs/common/utils.h"
#include "include/database/BlacklistRepo.h"
#include "include/database/GroupsRepo.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/SubIdentitiesRepo.h"

namespace Subscription {

    GroupUpdater *groupUpdater = new GroupUpdater;

    // V2-309: the scan itself lives in include/configs/sub/JsonScan.h, where it is
    // templated over the character type so a test can run it without Qt. This is the
    // QString adapter: same units in, same units out (QChars, not bytes).
    // JsonEndIdx is gone with it — Disect was its only caller, and keeping a second,
    // string-unaware brace counter around is how the bug would come back.
    QList<QString> Disect(const QString &str) {
        QList<QString> res = QList<QString>();
        for (const auto &range : JsonScan::SplitTopLevel(str.constData(), std::size_t(str.size())))
            res.append(str.mid(int(range.begin), int(range.size())));
        return res;
    }

    SingBoxSubType getSingBoxSubType(const QJsonDocument &doc) {
        if (doc.isObject()) {
            auto obj = doc.object();
            // A full config is only a full config when it carries inbounds to
            // run: this branch was commented out at some point, and every full
            // sing-box config since has been misread as an outbounds-only
            // subscription - the inbounds, routes and DNS the author wrote were
            // silently dropped on import. An explicitly empty `inbounds: []`
            // does not count: that is a subscription carrying outbounds, not a
            // runnable config.
            const auto inbounds = obj.value("inbounds").toArray();
            const bool hasInbound = !inbounds.isEmpty();
            const bool hasOutbound = obj.contains("outbounds") || obj.contains("endpoints");
            if (hasInbound && hasOutbound) return SingBoxSubType::fullConfig;
            if (hasOutbound) return SingBoxSubType::outboundInJson;
            if (obj.contains("type")) return SingBoxSubType::outboundObject;
            return SingBoxSubType::invalid;
        }
        if (doc.isArray() && !doc.array().empty()) {
            auto arr = doc.array();
            auto firstRaw = arr.first();
            if (firstRaw.isObject()) {
                auto obj = firstRaw.toObject();
                if (obj.contains("type")) return SingBoxSubType::outboundJsonArray;
            }
            return SingBoxSubType::invalid;
        }
        return SingBoxSubType::invalid;
    }

    // Xray uses "protocol" instead of sing-box's "type" field on outbounds, so
    // we can disambiguate by inspecting individual outbound objects rather than
    // the wrapper.
    XraySubType getXraySubType(const QJsonDocument &doc) {
        if (doc.isObject()) {
            auto obj = doc.object();
            if (obj.contains("outbounds")) {
                for (const auto &item : obj["outbounds"].toArray()) {
                    if (item.isObject() && item.toObject().contains("protocol")) {
                        return XraySubType::outboundInJson;
                    }
                }
            }
            if (obj.contains("protocol")) return XraySubType::outboundObject;
            return XraySubType::invalid;
        }
        if (doc.isArray() && !doc.array().empty()) {
            auto first = doc.array().first();
            if (first.isObject()) {
                auto obj = first.toObject();
                // Array of bare outbounds (each tagged with "protocol").
                if (obj.contains("protocol")) return XraySubType::outboundJsonArray;
                // Array of complete Xray configs (the "Xray JSON subscription"
                // format): each element carries an "outbounds" array of its own.
                // Require a "protocol"-tagged outbound so this only matches Xray
                // configs, not sing-box ones (whose outbounds use "type").
                if (obj.contains("outbounds")) {
                    for (const auto &item : obj["outbounds"].toArray()) {
                        if (item.isObject() && item.toObject().contains("protocol")) {
                            return XraySubType::configJsonArray;
                        }
                    }
                }
            }
        }
        return XraySubType::invalid;
    }

    // Convert a real Xray VLESS outbound (settings.vnext[0].address etc.) into
    // the simplified shape Throne's xrayVless::ParseFromJson expects. Returns
    // an empty object if the input doesn't have the expected structure.
    QJsonObject normalizeXrayVlessForParse(const QJsonObject &out) {
        if (out["protocol"].toString() != "vless") return {};
        auto settings = out["settings"].toObject();
        // Already in simplified form.
        if (settings.contains("address") && !settings.contains("vnext")) return out;
        auto vnext = settings["vnext"].toArray();
        if (vnext.isEmpty()) return {};
        auto first = vnext.first().toObject();
        if (first.isEmpty()) return {};
        auto users = first["users"].toArray();
        if (users.isEmpty()) return {};
        auto user = users.first().toObject();
        QJsonObject simpleSettings;
        simpleSettings["address"] = first["address"];
        simpleSettings["port"] = first["port"];
        simpleSettings["id"] = user["id"];
        simpleSettings["encryption"] = user.contains("encryption") ? user["encryption"] : QJsonValue("none");
        simpleSettings["flow"] = user["flow"];
        QJsonObject normalized = out;
        normalized["settings"] = simpleSettings;
        return normalized;
    }

    std::shared_ptr<Configs::Profile> makeProfileForXrayOutbound(const QJsonObject &out) {
        if (out.isEmpty()) return nullptr;
        auto protocol = out["protocol"].toString();
        // System protocols don't make sense as user profiles.
        if (protocol == "freedom" || protocol == "blackhole" || protocol == "dns" || protocol == "loopback") {
            return nullptr;
        }
        std::shared_ptr<Configs::Profile> ent;
        if (protocol == "vless") {
            if (auto normalized = normalizeXrayVlessForParse(out); !normalized.isEmpty()) {
                ent = Configs::ProfilesRepo::NewProfile("xrayvless");
                if (ent->XrayVLESS()->ParseFromJson(normalized)) return ent;
            }
        }
        ent = Configs::ProfilesRepo::NewProfile("custom");
        ent->Custom()->type = Configs::Custom::CustomXrayOutbound;
        ent->Custom()->config = QJsonObject2QString(out, false);
        if (auto tag = out["tag"].toString(); !tag.isEmpty()) ent->Custom()->name = tag;
        return ent;
    }

    void RawUpdater::update(const QString &str, bool needParse, bool isBase64Decoded) {
        // Base64 encoded subscription
        if (!isBase64Decoded) {
            if (auto str2 = DecodeB64IfValid(str); !str2.isEmpty()) {
                update(str2, true, true);
                return;
            }
        }

        std::shared_ptr<Configs::Profile> ent;

        // Json
        QJsonParseError error;
        auto doc = QJsonDocument::fromJson(str.toUtf8(), &error);
        if (error.error == QJsonParseError::NoError) {
            // Xray (checked first since its outbounds are tagged with
            // "protocol", which lets us cleanly disambiguate from sing-box
            // configs that share the "outbounds" wrapper).
            auto xrayType = getXraySubType(doc);
            if (xrayType == XraySubType::outboundObject) {
                if (auto e = makeProfileForXrayOutbound(doc.object()); e != nullptr) {
                    updated_order += e;
                }
                return;
            }
            if (xrayType == XraySubType::outboundInJson || xrayType == XraySubType::outboundJsonArray ||
                xrayType == XraySubType::configJsonArray) {
                updateXray(doc, xrayType);
                return;
            }

            // SingBox
            auto subType = getSingBoxSubType(doc);
            if (subType == SingBoxSubType::fullConfig) {
                ent = Configs::ProfilesRepo::NewProfile("custom");
                ent->Custom()->type = Configs::Custom::CustomFullConfig;
                ent->Custom()->config = str;
                updated_order += ent;
            } else if (subType == SingBoxSubType::outboundObject) {
                ent = Configs::ProfilesRepo::NewProfile("custom");
                ent->Custom()->type = Configs::Custom::CustomOutbound;
                ent->Custom()->config = str;
                updated_order += ent;
            } else if (subType == SingBoxSubType::outboundInJson || subType == SingBoxSubType::outboundJsonArray) {
                updateSingBox(doc, subType);
                return;
            }

            // SIP008
            if (str.contains("version") && str.contains("servers"))
            {
                updateSIP008(str);
                return;
            }

            return;
        }

        // Clash
        if (str.contains("proxies:")) {
            updateClash(str);
            return;
        }

        // Wireguard Config
        if (str.contains("[Interface]") && str.contains("[Peer]"))
        {
            updateWireguardFileConfig(str);
            return;
        }

        // Multi line
        if (str.count("\n") > 0 && needParse) {
            auto list = Disect(str);
            for (const auto &str2: list) {
                update(str2.trimmed(), false);
            }
            return;
        }

        // is comment or too short
        if (str.startsWith("//") || str.startsWith("#") || str.length() < 2) {
            return;
        }

        // Json base64 link format
        if (str.startsWith("json://")) {
            auto link = QUrl(str);
            if (!link.isValid()) return;
            auto dataBytes = DecodeB64IfValid(link.fragment().toUtf8(), QByteArray::Base64UrlEncoding);
            if (dataBytes.isEmpty()) return;
            auto data = QJsonDocument::fromJson(dataBytes).object();
            if (data.isEmpty()) return;
            if (data.contains("protocol")) {
                ent = Configs::ProfilesRepo::NewProfile("xray" + data["protocol"].toString());
            } else {
                ent = data["type"].toString() == "hysteria2" ? Configs::ProfilesRepo::NewProfile("hysteria") : Configs::ProfilesRepo::NewProfile(data["type"].toString());
            }
            if (ent->outbound->invalid) return;
            ent->outbound->ParseFromJson(data);
        }

        // phantom://add/ deep link
        if (str.startsWith("phantom://add/", Qt::CaseInsensitive)) {
            auto link = QUrl(str);
            if (!link.isValid()) return;
            auto dataBytes = DecodeB64IfValid(link.path().mid(1));
            if (dataBytes.isEmpty()) return;
            auto data = QJsonDocument::fromJson(dataBytes).object();
            if (data.isEmpty()) return;
            if (data.contains("protocol")) {
                ent = Configs::ProfilesRepo::NewProfile("xray" + data["protocol"].toString());
            } else {
                ent = data["type"].toString() == "hysteria2" ? Configs::ProfilesRepo::NewProfile("hysteria") : Configs::ProfilesRepo::NewProfile(data["type"].toString());
            }
            if (ent->outbound->invalid) return;
            ent->outbound->ParseFromJson(data);
        }

        // Json
        if (str.startsWith('{')) {
            ent = Configs::ProfilesRepo::NewProfile("custom");
            auto custom = ent->Custom();
            auto obj = QString2QJsonObject(str);
            if (obj.contains("outbounds")) {
                custom->type = Configs::Custom::CustomFullConfig;
                custom->config = str;
            } else if (obj.contains("server")) {
                custom->type = Configs::Custom::CustomOutbound;
                custom->config = str;
            } else {
                return;
            }
        }

        // SOCKS
        if (str.startsWith("socks5://") || str.startsWith("socks4://") ||
            str.startsWith("socks4a://") || str.startsWith("socks://")) {
            ent = Configs::ProfilesRepo::NewProfile("socks");
            auto ok = ent->Socks()->ParseFromLink(str);
            if (!ok) return;
        }

        // HTTP
        if (str.startsWith("http://") || str.startsWith("https://")) {
            ent = Configs::ProfilesRepo::NewProfile("http");
            auto ok = ent->Http()->ParseFromLink(str);
            if (!ok) return;
        }

        // ShadowSocks
        if (str.startsWith("ss://")) {
            ent = Configs::ProfilesRepo::NewProfile("shadowsocks");
            auto ok = ent->ShadowSocks()->ParseFromLink(str);
            if (!ok) return;
        }

        // VMess
        if (str.startsWith("vmess://")) {
            ent = Configs::ProfilesRepo::NewProfile("vmess");
            auto ok = ent->VMess()->ParseFromLink(str);
            if (!ok) return;
        }

        // VLESS
        if (str.startsWith("vless://")) {
            if (Configs::useXrayVless(str)) {
                ent = Configs::ProfilesRepo::NewProfile("xrayvless");
                auto ok = ent->XrayVLESS()->ParseFromLink(str);
                if (!ok) return;
            } else {
                ent = Configs::ProfilesRepo::NewProfile("vless");
                auto ok = ent->VLESS()->ParseFromLink(str);
                if (!ok) return;
            }
        }

        // Trojan
        if (str.startsWith("trojan://")) {
            ent = Configs::ProfilesRepo::NewProfile("trojan");
            auto ok = ent->Trojan()->ParseFromLink(str);
            if (!ok) return;
        }

        // AnyTLS
        if (str.startsWith("anytls://")) {
            ent = Configs::ProfilesRepo::NewProfile("anytls");
            auto ok = ent->AnyTLS()->ParseFromLink(str);
            if (!ok) return;
        }

        // Mieru (mierus:// is the "simple" sharing link; the base64 "standard"
        // mieru:// link is rejected inside ParseFromLink rather than mis-parsed)
        if (str.startsWith("mierus://") || str.startsWith("mieru://")) {
            ent = Configs::ProfilesRepo::NewProfile("mieru");
            auto ok = ent->Mieru()->ParseFromLink(str);
            if (!ok) return;
        }

        // Hysteria
        if (str.startsWith("hysteria://") || str.startsWith("hysteria2://") || str.startsWith("hy2://")) {
            ent = Configs::ProfilesRepo::NewProfile("hysteria");
            auto ok = ent->Hysteria()->ParseFromLink(str);
            if (!ok) return;
        }

        // TUIC
        if (str.startsWith("tuic://")) {
            ent = Configs::ProfilesRepo::NewProfile("tuic");
            auto ok = ent->TUIC()->ParseFromLink(str);
            if (!ok) return;
        }

        // Juicity
        if (str.startsWith("juicity://")) {
            ent = Configs::ProfilesRepo::NewProfile("juicity");
            auto ok = ent->Juicity()->ParseFromLink(str);
            if (!ok) return;
        }

        // TrustTunnel
        if (str.startsWith("tt://")) {
            ent = Configs::ProfilesRepo::NewProfile("trusttunnel");
            auto ok = ent->TrustTunnel()->ParseFromLink(str);
            if (!ok) return;
        }

        // ShadowTLS
        if (str.startsWith("shadowtls://")) {
            ent = Configs::ProfilesRepo::NewProfile("shadowtls");
            auto ok = ent->ShadowTLS()->ParseFromLink(str);
            if (!ok) return;
        }

        // Wireguard
        if (str.startsWith("wg://")) {
            ent = Configs::ProfilesRepo::NewProfile("wireguard");
            auto ok = ent->Wireguard()->ParseFromLink(str);
            if (!ok) return;
        }

        // SSH
        if (str.startsWith("ssh://")) {
            ent = Configs::ProfilesRepo::NewProfile("ssh");
            auto ok = ent->SSH()->ParseFromLink(str);
            if (!ok) return;
        }

        // Naive
        if (str.startsWith("naive+https://") || str.startsWith("naive+quic://")) {
            ent = Configs::ProfilesRepo::NewProfile("naive");
            auto ok = ent->Naive()->ParseFromLink(str);
            if (!ok) return;
        }

        if (ent == nullptr) return;

        // End
        updated_order += ent;
    }

    void RawUpdater::updateSingBox(const QJsonDocument &doc, SingBoxSubType type)
    {
        QJsonArray outbounds, endpoints;
        if (type == SingBoxSubType::outboundInJson) {
            auto json = doc.object();
            outbounds = json["outbounds"].toArray();
            endpoints = json["endpoints"].toArray();
        } else if (type == SingBoxSubType::outboundJsonArray) {
            outbounds = doc.array();
        } else {
            return;
        }
        QJsonArray items;
        for (const auto& outbound : outbounds)
        {
            if (!outbound.isObject()) continue;
            items.append(outbound.toObject());
        }
        for (const auto& endpoint : endpoints)
        {
            if (!endpoint.isObject()) continue;
            items.append(endpoint.toObject());
        }

        for (const auto& o : items)
        {
            auto out = o.toObject();
            if (out.isEmpty())
            {
                MW_show_log("invalid outbound of type: " + o.type());
                continue;
            }

            std::shared_ptr<Configs::Profile> ent;

            // SOCKS
            if (out["type"] == "socks") {
                ent = Configs::ProfilesRepo::NewProfile("socks");
                auto ok = ent->Socks()->ParseFromJson(out);
                if (!ok) continue;
            }

            // HTTP
            if (out["type"] == "http") {
                ent = Configs::ProfilesRepo::NewProfile("http");
                auto ok = ent->Http()->ParseFromJson(out);
                if (!ok) continue;
            }

            // ShadowSocks
            if (out["type"] == "shadowsocks") {
                ent = Configs::ProfilesRepo::NewProfile("shadowsocks");
                auto ok = ent->ShadowSocks()->ParseFromJson(out);
                if (!ok) continue;
            }

            // VMess
            if (out["type"] == "vmess") {
                ent = Configs::ProfilesRepo::NewProfile("vmess");
                auto ok = ent->VMess()->ParseFromJson(out);
                if (!ok) continue;
            }

            // VLESS
            if (out["type"] == "vless") {
                ent = Configs::ProfilesRepo::NewProfile("vless");
                auto ok = ent->VLESS()->ParseFromJson(out);
                if (!ok) continue;
            }

            // Trojan
            if (out["type"] == "trojan") {
                ent = Configs::ProfilesRepo::NewProfile("trojan");
                auto ok = ent->Trojan()->ParseFromJson(out);
                if (!ok) continue;
            }

            // AnyTLS
            if (out["type"] == "anytls") {
                ent = Configs::ProfilesRepo::NewProfile("anytls");
                auto ok = ent->AnyTLS()->ParseFromJson(out);
                if (!ok) continue;
            }

            // Mieru
            if (out["type"] == "mieru") {
                ent = Configs::ProfilesRepo::NewProfile("mieru");
                auto ok = ent->Mieru()->ParseFromJson(out);
                if (!ok) continue;
            }

            // Hysteria
            if (out["type"] == "hysteria" || out["type"] == "hysteria2") {
                ent = Configs::ProfilesRepo::NewProfile("hysteria");
                auto ok = ent->Hysteria()->ParseFromJson(out);
                if (!ok) continue;
            }

            // TUIC
            if (out["type"] == "tuic") {
                ent = Configs::ProfilesRepo::NewProfile("tuic");
                auto ok = ent->TUIC()->ParseFromJson(out);
                if (!ok) continue;
            }

            // Juicity
            if (out["type"] == "juicity") {
                ent = Configs::ProfilesRepo::NewProfile("juicity");
                auto ok = ent->Juicity()->ParseFromJson(out);
                if (!ok) continue;
            }

            // TrustTunnel
            if (out["type"] == "trusttunnel") {
                ent = Configs::ProfilesRepo::NewProfile("trusttunnel");
                auto ok = ent->TrustTunnel()->ParseFromJson(out);
                if (!ok) continue;
            }

            // ShadowTLS
            if (out["type"] == "shadowtls") {
                ent = Configs::ProfilesRepo::NewProfile("shadowtls");
                auto ok = ent->ShadowTLS()->ParseFromJson(out);
                if (!ok) continue;
            }

            // Wireguard
            if (out["type"] == "wireguard") {
                ent = Configs::ProfilesRepo::NewProfile("wireguard");
                auto ok = ent->Wireguard()->ParseFromJson(out);
                if (!ok) continue;
            }

            // SSH
            if (out["type"] == "ssh") {
                ent = Configs::ProfilesRepo::NewProfile("ssh");
                auto ok = ent->SSH()->ParseFromJson(out);
                if (!ok) continue;
            }

            // Naive
            if (out["type"] == "naive") {
                ent = Configs::ProfilesRepo::NewProfile("naive");
                auto ok = ent->Naive()->ParseFromJson(out);
                if (!ok) continue;
            }

            if (ent == nullptr) continue;

            updated_order += ent;
        }
    }

    void RawUpdater::updateXray(const QJsonDocument &doc, XraySubType type)
    {
        // "Xray JSON subscription": an array of complete, self-contained Xray
        // configs. Each element carries its own inbounds/outbounds/routing and
        // often relies on balancers and dialerProxy chains between its
        // outbounds, so it can't be flattened into individual proxies without
        // losing that logic. Import each as a CustomXrayFullConfig — the whole
        // config runs verbatim as Throne's Xray instance behind a socks bridge.
        if (type == XraySubType::configJsonArray) {
            for (const auto &c : doc.array()) {
                if (!c.isObject()) continue;
                auto cfg = c.toObject();
                if (!cfg.contains("outbounds")) continue;
                // Drop the subscription's own client inbounds (typically socks
                // 10808 / http 10809). Throne injects its own bridge inbound at
                // build time and routes everything through it; the bundled
                // inbounds are never in the traffic path and would only risk
                // port-bind conflicts. Safe here because none of these configs'
                // routing rules match on inboundTag.
                cfg.remove("inbounds");
                auto ent = Configs::ProfilesRepo::NewProfile("custom");
                ent->Custom()->type = Configs::Custom::CustomXrayFullConfig;
                ent->Custom()->config = QJsonObject2QString(cfg, false);
                if (auto remarks = cfg["remarks"].toString(); !remarks.isEmpty()) ent->Custom()->name = remarks;
                updated_order += ent;
            }
            return;
        }

        QJsonArray outbounds;
        if (type == XraySubType::outboundInJson) {
            outbounds = doc.object()["outbounds"].toArray();
        } else if (type == XraySubType::outboundJsonArray) {
            outbounds = doc.array();
        } else {
            return;
        }
        for (const auto &o : outbounds) {
            if (!o.isObject()) continue;
            if (auto e = makeProfileForXrayOutbound(o.toObject()); e != nullptr) {
                updated_order += e;
            }
        }
    }

    // fkYAML picks the input encoding from the first four bytes: a NUL among
    // them makes it decode the whole document as UTF-16/UTF-32, and those
    // decoders walk the buffer in fixed strides without an end check, so a body
    // whose length isn't a multiple of the stride reads out of bounds (#1746).
    // Well-formed UTF-8 with no NUL byte can match neither a UTF-16/32
    // signature nor a non-UTF-8 BOM, which pins the parser to its UTF-8 path.
    // NUL is not a legal YAML stream character anyway, so dropping it here
    // cannot lose anything a conforming subscription could have sent.
    std::string sanitizeClashYaml(const QString &str) {
        QString normalized = str;
        normalized.remove(QChar(QChar::Null));
        if (normalized.startsWith(QChar(QChar::ByteOrderMark))) normalized.remove(0, 1);
        return normalized.toStdString(); // toStdString() == toUtf8(): always well-formed
    }

    void RawUpdater::updateClash(const QString& str)
    {
        try {
            fkyaml::node node = fkyaml::node::deserialize(sanitizeClashYaml(str));
            clash::Clash clash_config = node.get_value<clash::Clash>();
    
            for (const auto& out : clash_config.proxies)
            {
                std::shared_ptr<Configs::Profile> ent;
    
                // SOCKS
                if (out.type == "socks5") {
                    ent = Configs::ProfilesRepo::NewProfile("socks");
                    auto ok = ent->Socks()->ParseFromClash(out);
                    if (!ok) continue;
                }
    
                // HTTP
                if (out.type == "http") {
                    ent = Configs::ProfilesRepo::NewProfile("http");
                    auto ok = ent->Http()->ParseFromClash(out);
                    if (!ok) continue;
                }
    
                // ShadowSocks
                if (out.type == "ss") {
                    ent = Configs::ProfilesRepo::NewProfile("shadowsocks");
                    auto ok = ent->ShadowSocks()->ParseFromClash(out);
                    if (!ok) continue;
                }
    
                // VMess
                if (out.type == "vmess") {
                    ent = Configs::ProfilesRepo::NewProfile("vmess");
                    auto ok = ent->VMess()->ParseFromClash(out);
                    if (!ok) continue;
                }
    
                // VLESS
                if (out.type == "vless") {
                    if (out.network == "xhttp" || (!out.encryption.empty() && out.encryption != "none")) {
                        ent = Configs::ProfilesRepo::NewProfile("xrayvless");
                        auto ok = ent->XrayVLESS()->ParseFromClash(out);
                        if (!ok) continue;
                    } else {
                        ent = Configs::ProfilesRepo::NewProfile("vless");
                        auto ok = ent->VLESS()->ParseFromClash(out);
                        if (!ok) continue;
                    }
                }
    
                // Trojan
                if (out.type == "trojan") {
                    ent = Configs::ProfilesRepo::NewProfile("trojan");
                    auto ok = ent->Trojan()->ParseFromClash(out);
                    if (!ok) continue;
                }
    
                // AnyTLS
                if (out.type == "anytls") {
                    ent = Configs::ProfilesRepo::NewProfile("anytls");
                    auto ok = ent->AnyTLS()->ParseFromClash(out);
                    if (!ok) continue;
                }
    
                // Hysteria
                if (out.type == "hysteria" || out.type == "hysteria2") {
                    ent = Configs::ProfilesRepo::NewProfile("hysteria");
                    auto ok = ent->Hysteria()->ParseFromClash(out);
                    if (!ok) continue;
                }
    
                // TUIC
                if (out.type == "tuic") {
                    ent = Configs::ProfilesRepo::NewProfile("tuic");
                    auto ok = ent->TUIC()->ParseFromClash(out);
                    if (!ok) continue;
                }
    
                // SSH
                if (out.type == "ssh") {
                    ent = Configs::ProfilesRepo::NewProfile("ssh");
                    auto ok = ent->SSH()->ParseFromClash(out);
                    if (!ok) continue;
                }
    
                if (ent == nullptr) continue;
    
                updated_order += ent;
            }
        // Hostile subscription bodies reach the parser here, and it can fail with
        // more than fkyaml::exception (std::bad_alloc / std::length_error from an
        // oversized allocation, anything a from_node() overload throws), so catch
        // broadly rather than letting an import take the app down.
        } catch (const std::exception &ex) {
            auto msg = QString::fromUtf8(ex.what());
            if (!silent) {
                runOnUiThread([=] {
                    MessageBoxWarning("YAML Exception", msg);
                });
            } else {
                MW_show_log("YAML Exception: " + msg);
            }
        } catch (...) {
            if (!silent) {
                runOnUiThread([] {
                    MessageBoxWarning("YAML Exception", QObject::tr("Failed to parse the Clash configuration."));
                });
            } else {
                MW_show_log("YAML Exception: " + QObject::tr("Failed to parse the Clash configuration."));
            }
        }
    }

    void RawUpdater::updateWireguardFileConfig(const QString& str)
    {
        auto ent = Configs::ProfilesRepo::NewProfile("wireguard");
        auto ok = ent->Wireguard()->ParseFromLink(str);
        if (!ok) return;
        updated_order += ent;
    }

    void RawUpdater::updateSIP008(const QString& str)
    {
        auto json = QString2QJsonObject(str);

        for (const auto& o : json["servers"].toArray())
        {
            auto out = o.toObject();
            if (out.isEmpty())
            {
                MW_show_log("invalid server object");
                continue;
            }

            auto ent = Configs::ProfilesRepo::NewProfile("shadowsocks");
            auto ok = ent->ShadowSocks()->ParseFromSIP008(out);
            if (!ok) continue;
            updated_order += ent;
        }
    }

    // 在新的 thread 运行
    void GroupUpdater::AsyncUpdate(const QString &str, int _sub_gid, const std::function<void()> &finish, bool showDiff) {
        auto content = str.trimmed();
        bool asURL = false;
        bool createNewGroup = false;

        if (_sub_gid < 0 && (content.startsWith("http://") || content.startsWith("https://"))) {
            auto items = QStringList{
                QObject::tr("Add profiles to this group"),
                QObject::tr("Create new subscription group"),
                QObject::tr("Import HTTP proxy profile"),
            };
            bool ok;
            auto a = QInputDialog::getItem(nullptr,
                                           QObject::tr("url detected"),
                                           QObject::tr("%1\nHow to update?").arg(content),
                                           items, 0, false, &ok);
            if (!ok) {
                // The caller's finish must run on this path too: callers use it
                // to drop their "an update is in flight" flag, and a flag left
                // standing locks every later update out of the UI for good.
                if (finish != nullptr) finish();
                return;
            }
            switch (items.indexOf(a)) {
                case 1: createNewGroup = true;
                case 0: asURL = true; break;
            }
        }

        runOnNewThread([=,this] {
            auto gid = _sub_gid;
            if (createNewGroup) {
                auto group = Configs::GroupsRepo::NewGroup();
                group->name = QUrl(str).host();
                group->url = str;
                Configs::dataManager->groupsRepo->AddGroup(group);
                gid = group->id;
                MW_dialog_message(MwMessage::SubscriptionNewGroup, {});
            }
            // `finish` drops the caller's "update in flight" flag, and callers
            // are locked out for as long as it stands. Run it from a destructor
            // so it happens even if the update itself blows up halfway through,
            // not only on the path where everything below succeeds.
            struct RunFinish {
                const std::function<void()> &f;
                ~RunFinish() {
                    if (f != nullptr) f();
                }
            } runFinish{finish};
            Update(str, gid, asURL, showDiff);
            emit asyncUpdateCallback(gid);
        });
    }

    void GroupUpdater::AsyncImportBatch(const QStringList &payloads, const std::function<void()> &finish) {
        if (payloads.isEmpty()) return;

        runOnNewThread([=,this] {
            Configs::dataManager->settingsRepo->imported_count = 0;
            auto rawUpdater = std::make_unique<RawUpdater>();

            MW_show_log(">>>>>>>> " + QObject::tr("Processing subscription data..."));
            for (const auto &payload: payloads) {
                rawUpdater->update(payload.trimmed());
            }
            if (!Configs::dataManager->profilesRepo->AddProfileBatch(rawUpdater->updated_order, rawUpdater->gid_add_to)) {
                MW_show_log(QObject::tr("Failed to save imported profiles."));
                MW_dialog_message(MwMessage::SubscriptionFinished, {});
                if (finish != nullptr) finish();
                return;
            }
            MW_show_log(">>>>>>>> " + QObject::tr("Process complete, applying..."));

            Configs::dataManager->settingsRepo->imported_count = rawUpdater->updated_order.count();
            MW_dialog_message(MwMessage::SubscriptionFinished, {});
            emit asyncUpdateCallback(rawUpdater->gid_add_to);
            if (finish != nullptr) finish();
        });
    }

    // BatchDeleteProfiles silently keeps the running profile by dropping its id
    // from the list it was handed; trusting the request duplicates it (#1753).
    struct DeleteOutcome {
        bool ok = false;
        QList<int> deleted;
        QList<int> kept;
    };

    DeleteOutcome deleteProfiles(QList<int> ids) {
        DeleteOutcome outcome;
        const QSet<int> requested(ids.begin(), ids.end());
        outcome.ok = Configs::dataManager->profilesRepo->BatchDeleteProfiles(
            ids, Configs::dataManager->settingsRepo->allow_stopping_active_profile);
        const QSet<int> deleted(ids.begin(), ids.end());
        outcome.deleted = std::move(ids);
        for (int id : requested) {
            if (!deleted.contains(id)) outcome.kept << id;
        }
        return outcome;
    }

    // Who the group's reference server was, taken before a refresh can delete it.
    //
    // A refresh with "clear servers" on, or one where the provider changed the
    // server enough to break the identity match, deletes the reference row and
    // adds the same server back under a new id. The group then points at an id
    // that no longer exists, and every pipeline run on it stops at once with
    // "the reference server no longer exists" - seen for real on 2026-09-23,
    // where a group's reference had been id 2 and its servers had all been
    // re-created two days earlier.
    struct ReferenceMemo {
        QString key;
        QString name;
    };

    ReferenceMemo rememberReference(const std::shared_ptr<Configs::Group> &group) {
        ReferenceMemo memo;
        if (group == nullptr || group->reference_profile_id < 0) return memo;
        const auto reference = Configs::dataManager->profilesRepo->GetProfile(group->reference_profile_id);
        if (reference == nullptr || reference->outbound == nullptr) return memo;
        memo.key = Configs::ProfileFilter::IdentityKey(reference);
        memo.name = reference->outbound->name;
        return memo;
    }

    // Points the group back at the same server when the refresh re-created it.
    // Identity first - it is what the diff and the blacklist trust - and the
    // exact name only when no identity matches, since providers rotate keys
    // and ports under an unchanged name far more often than the reverse.
    void rebindReference(const std::shared_ptr<Configs::Group> &group, const int sourceGroupID,
                         const ReferenceMemo &memo) {
        if (group == nullptr || memo.key.isEmpty()) return;
        if (Configs::dataManager->profilesRepo->GetProfile(group->reference_profile_id) != nullptr) return;

        const auto source = Configs::dataManager->groupsRepo->GetGroup(sourceGroupID);
        if (source == nullptr) return;
        const auto profiles = Configs::dataManager->profilesRepo->GetProfileBatch(source->Profiles());
        int found = -1;
        for (const auto &ent : profiles) {
            if (ent == nullptr || ent->outbound == nullptr) continue;
            if (Configs::ProfileFilter::IdentityKey(ent) == memo.key) { found = ent->id; break; }
        }
        if (found < 0) {
            for (const auto &ent : profiles) {
                if (ent == nullptr || ent->outbound == nullptr) continue;
                if (ent->type == "chain" || ent->type == "autoselector") continue;
                if (ent->outbound->name == memo.name) { found = ent->id; break; }
            }
        }

        if (found < 0) {
            MW_show_log(QObject::tr("[sub] \"%1\": the reference server \"%2\" is gone from the "
                                    "subscription. Choose a new one, or test-plan runs on this group "
                                    "will stop.")
                            .arg(group->name, memo.name));
            return;
        }
        group->reference_profile_id = found;
        Configs::dataManager->groupsRepo->Save(group);
        MW_show_log(QObject::tr("[sub] \"%1\": the reference server \"%2\" was re-created by the "
                                "update; the group now points at its new copy.")
                        .arg(group->name, memo.name));
    }

    void GroupUpdater::Update(const QString &_str, int _sub_gid, bool _not_sub_as_url, bool showDiff) {
        // 创建 rawUpdater
        Configs::dataManager->settingsRepo->imported_count = 0;
        auto rawUpdater = std::make_unique<RawUpdater>();
        rawUpdater->gid_add_to = _sub_gid;

        // 准备
        QString sub_user_info;
        bool asURL = _sub_gid >= 0 || _not_sub_as_url; // 把 _str 当作 url 处理（下载内容）
        auto content = _str.trimmed();
        auto group = Configs::dataManager->groupsRepo->GetGroup(_sub_gid);
        if (group != nullptr && group->archive) return;

        // 网络请求
        if (asURL) {
            auto groupName = group == nullptr ? content : group->name;
            MW_show_log(">>>>>>>> " + QObject::tr("Requesting subscription: %1").arg(groupName));

            // A subscription may carry its own client persona; without one the
            // request falls back to the application-wide settings.
            const auto identity = group == nullptr
                                      ? nullptr
                                      : Configs::dataManager->subIdentitiesRepo->GetIdentity(group->identity_id);
            auto resp = NetworkRequestHelper::HttpGet(content, Configs::dataManager->settingsRepo->sub_send_hwid,
                                                      false, identity.get());
            if (!resp.error.isEmpty()) {
                MW_show_log("<<<<<<<< " + QObject::tr("Requesting subscription %1 error: %2").arg(groupName, resp.error + "\n" + resp.data));
                return;
            }

            content = resp.data;
            sub_user_info = NetworkRequestHelper::GetHeader(resp.header, "Subscription-UserInfo");

            MW_show_log("<<<<<<<< " + QObject::tr("Subscription request fininshed: %1").arg(groupName));
        }

        QList<std::shared_ptr<Configs::Profile>> in;
        // Profiles the subscription does not own and must never touch. An auto
        // selector is local state that tracks the group rather than a server the
        // remote sent us, so leaving it in the diff would report it as removed
        // on every single refresh and then delete it. Positions are kept so a
        // refresh does not shuffle the group either.
        QList<QPair<int, int>> sticky; // (position in the group, profile id)
        QSet<int> stickyIDs;
        // Profiles this refresh invalidated: deleted outright, or kept under the
        // same id with different settings. A running auto selector that built
        // any of them can no longer trust its config.
        QList<int> disturbed;
        // Only a group that really emptied makes "everything below is new" true.
        bool cleared = false;

        // Before anything below can delete a reference. With cross-group
        // references, refreshing a donor group must rebind every group that
        // borrowed one of its servers, not only the donor itself.
        QHash<int, ReferenceMemo> referenceMemos;
        if (group != nullptr) {
            for (const int ownerID : Configs::dataManager->groupsRepo->GetAllGroupIds()) {
                const auto owner = Configs::dataManager->groupsRepo->GetGroup(ownerID);
                if (owner == nullptr || owner->reference_profile_id < 0) continue;
                const auto reference = Configs::dataManager->profilesRepo->GetProfile(owner->reference_profile_id);
                if (reference == nullptr || reference->gid != group->id) continue;
                const auto memo = rememberReference(owner);
                if (!memo.key.isEmpty()) referenceMemos.insert(ownerID, memo);
            }
        }

        if (group != nullptr) {
            group->sub_last_update = QDateTime::currentMSecsSinceEpoch() / 1000;
            group->info = sub_user_info;
            Configs::dataManager->groupsRepo->Save(group);
            // Work from one membership snapshot: marker sorting and UI updates
            // may run while this refresh is being prepared.
            const auto currentProfiles = group->Profiles();
            for (int i = 0; i < currentProfiles.size(); i++) {
                auto ent = Configs::dataManager->profilesRepo->GetProfile(currentProfiles[i]);
                if (ent == nullptr || ent->type != "autoselector") continue;
                sticky << qMakePair(i, currentProfiles[i]);
                stickyIDs.insert(currentProfiles[i]);
            }
        // V-P05: parse the incoming subscription first, before any clearing.
        // An empty or invalid response must not wipe existing profiles.
        MW_show_log(">>>>>>>> " + QObject::tr("Processing subscription data..."));
        rawUpdater->update(content);
        content.clear();

        if (Configs::dataManager->settingsRepo->sub_clear) {
            if (rawUpdater->updated_order.isEmpty()) {
                MW_show_log(QObject::tr("Subscription update produced no profiles; keeping existing servers."));
                return;
            }

            MW_show_log(QObject::tr("Clearing servers..."));
            QList<int> clear_ids;
            for (int id : currentProfiles) {
                if (!stickyIDs.contains(id)) clear_ids << id;
            }
            const auto outcome = deleteProfiles(clear_ids);
            if (!outcome.ok) {
                runOnUiThread([=] {
                    MessageBoxWarning("Internal Error", "DB Error when deleting profiles, Please try again.");
                });
                return;
            }
            disturbed = outcome.deleted;
            // A survivor still belongs to the subscription: fall through to the diff.
            cleared = outcome.kept.isEmpty();
        }
        if (!cleared) {
            for (const auto &ent : Configs::dataManager->profilesRepo->GetProfileBatch(group->Profiles())) {
                if (ent != nullptr && !stickyIDs.contains(ent->id)) in << ent;
            }
        }
    }

        // v2: subscription blacklist. Struck out here, between parsing and
        // AddProfileBatch, which is the only moment a banned server can be made
        // never to exist: after the batch it would already be in the group and in
        // the database, and the diff below would report it as newly added.
        //
        // A banned server still sitting in the group from before is handled by
        // the diff itself - absent from the incoming order, it lands in `only_in`
        // and is deleted by this same refresh. That is what makes "struck out at
        // once" true for servers banned without being deleted.
        int blacklisted = 0;
        if (group != nullptr) {
            const auto keys = Configs::dataManager->blacklistRepo->KeysFor(group->id);
            if (!keys.isEmpty()) {
                rawUpdater->updated_order.removeIf([&](const std::shared_ptr<Configs::Profile>& ent) {
                    const bool hit = keys.contains(Configs::ProfileFilter::IdentityKey(ent));
                    if (hit) ++blacklisted;
                    return hit;
                });
                if (blacklisted == 0) {
                    // The key is derived from ExportIdentity, and an upstream
                    // change to it makes every stored key stale at once. Nothing
                    // matching, while a list exists, is the only symptom of that.
                    MW_show_log(QObject::tr("[sub] \"%1\": %2 blacklist entries, none matched this "
                                            "update - the stored keys may be stale.")
                                    .arg(group->name)
                                    .arg(keys.size()));
                } else {
                    MW_show_log(QObject::tr("[sub] \"%1\": %2 blacklisted server(s) skipped")
                                    .arg(group->name)
                                    .arg(blacklisted));
                }
            }
        }

        if (!Configs::dataManager->profilesRepo->AddProfileBatch(rawUpdater->updated_order, rawUpdater->gid_add_to)) {
            MW_show_log(QObject::tr("DB Error when adding profiles, Please try again."));
            MW_dialog_message(MwMessage::SubscriptionFinished, {});
            return;
        }
        MW_show_log(">>>>>>>> " + QObject::tr("Process complete, applying..."));

        if (group != nullptr) {
            QList<std::shared_ptr<Configs::Profile>> out_all;
            for (const auto &ent : Configs::dataManager->profilesRepo->GetProfileBatch(group->Profiles())) {
                if (ent != nullptr && !stickyIDs.contains(ent->id)) out_all << ent;
            }

            QString change_text;

            if (cleared) {
                // all is new profile
                if (out_all.size() >= 1000) {
                    change_text += "[+] " + Int2String(out_all.size()) + " profiles\n";
                } else {
                    for (const auto &ent: out_all) {
                        change_text += "[+] " + ent->outbound->DisplayTypeAndName() + "\n";
                    }
                }
            } else {
                QList<std::shared_ptr<Configs::Profile>> update_keep;
                QList<std::shared_ptr<Configs::Profile>> update_del;
                QList<std::shared_ptr<Configs::Profile>> only_out;
                QList<std::shared_ptr<Configs::Profile>> only_in;
                QList<std::shared_ptr<Configs::Profile>> out;
                // find and delete not updated profile by ProfileFilter
                Configs::ProfileFilter::OnlyInSrc_ByPointer(out_all, in, out);
                Configs::ProfileFilter::OnlyInSrc(in, out, only_in, false);
                Configs::ProfileFilter::OnlyInSrc(out, in, only_out, false);
                Configs::ProfileFilter::Common(in, out, update_keep, update_del, false);

                QList<std::shared_ptr<Configs::Profile>> changed_old;
                QList<std::shared_ptr<Configs::Profile>> changed_new;
                Configs::ProfileFilter::ChangedByIdentity(only_in, only_out, changed_old, changed_new);

                QString notice_added;
                QString notice_deleted;
                QString notice_updated;
                if (only_out.size() < 1000)
                {
                    for (const auto &ent: only_out) {
                        notice_added += "[+] " + ent->outbound->DisplayTypeAndName() + "\n";
                    }
                } else
                {
                    notice_added += QString("[+] ") + "added " + Int2String(only_out.size()) + "\n";
                }
                if (changed_new.size() < 1000)
                {
                    for (const auto &ent: changed_new) {
                        notice_updated += "[~] " + ent->outbound->DisplayTypeAndName() + "\n";
                    }
                } else
                {
                    notice_updated += QString("[~] ") + "updated " + Int2String(changed_new.size()) + "\n";
                }
                if (only_in.size() < 1000)
                {
                    for (const auto &ent: only_in) {
                        notice_deleted += "[-] " + ent->outbound->DisplayTypeAndName() + "\n";
                    }
                } else
                {
                    notice_deleted += QString("[-] ") + "deleted " + Int2String(only_in.size()) + "\n";
                }


                QHash<Configs::Profile *, int> supersededBy;
                for (int i = 0; i < update_del.size() && i < update_keep.size(); ++i) {
                    supersededBy[update_del[i].get()] = update_keep[i]->id;
                }
                for (int i = 0; i < changed_new.size(); ++i) {
                    const auto &oldEnt = changed_old[i];
                    oldEnt->outbound = changed_new[i]->outbound;
                    oldEnt->name = oldEnt->outbound->name;
                    Configs::dataManager->profilesRepo->Save(oldEnt);
                    supersededBy[changed_new[i].get()] = oldEnt->id;
                    // Same id, different server: anything already running on it
                    // is now working from a stale config.
                    disturbed << oldEnt->id;
                }

                // Sort according to order in remote, then publish the complete
                // list under the group lock rather than exposing a half rebuild.
                const auto previousOrder = group->Profiles();
                QList<int> updatedProfiles;
                for (const auto &ent: rawUpdater->updated_order) {
                    auto it = supersededBy.find(ent.get());
                    if (it != supersededBy.end()) {
                        updatedProfiles.append(it.value());
                    } else {
                        updatedProfiles.append(ent->id);
                    }
                }
                for (const auto &[position, id] : sticky) {
                    updatedProfiles.insert(std::min<qsizetype>(position, updatedProfiles.size()), id);
                }
                group->ReplaceProfiles(updatedProfiles);
                Configs::dataManager->groupsRepo->Save(group);

                // cleanup
                QList<int> del_ids;
                for (const auto &ent: out_all) {
                    if (!group->HasProfile(ent->id)) {
                        del_ids.append(ent->id);
                    }
                }
                const auto outcome = deleteProfiles(del_ids);
                if (!outcome.ok) {
                    runOnUiThread([=] {
                       MessageBoxWarning("Internal error", "DB Error when deleting profiles, data may be corrupted");
                    });
                }
                disturbed << outcome.deleted;

                // Nothing rebuilds group->profiles from the rows; a survivor left
                // out here is orphaned for good.
                QString notice_kept;
                auto keptProfiles = group->Profiles();
                for (int id : outcome.kept) {
                    if (keptProfiles.contains(id)) continue;
                    const auto position = previousOrder.indexOf(id);
                    keptProfiles.insert(position < 0 ? keptProfiles.size()
                                                     : std::min<qsizetype>(position, keptProfiles.size()), id);
                    if (auto ent = Configs::dataManager->profilesRepo->GetProfile(id); ent != nullptr) {
                        notice_kept += "[=] " + ent->outbound->DisplayTypeAndName() + "\n";
                    }
                }
                if (!outcome.kept.isEmpty()) {
                    group->ReplaceProfiles(keptProfiles);
                    Configs::dataManager->groupsRepo->Save(group);
                }

                change_text = "\n" + QObject::tr("Added %1 profiles:\n%2\nUpdated %3 profiles:\n%4\nDeleted %5 Profiles:\n%6")
                                         .arg(only_out.length())
                                         .arg(notice_added)
                                         .arg(changed_old.length())
                                         .arg(notice_updated)
                                         .arg(only_in.length())
                                         .arg(notice_deleted);
                if (!notice_kept.isEmpty()) {
                    change_text += "\n" + QObject::tr("Still in use, so kept instead of deleted:\n%1").arg(notice_kept);
                }
                if (only_out.length() + only_in.length() + changed_old.length() == 0) change_text = QObject::tr("Nothing");
            }

            // v2: subscription blacklist - counted in the diff, so a refresh that
            // "did nothing" can be told apart from one that struck out ten
            // servers the user had banned.
            if (blacklisted > 0) {
                change_text = QStringLiteral("[×] ") +
                              QObject::tr("blacklisted %1").arg(blacklisted) + "\n" + change_text;
            }

            MW_show_log("<<<<<<<< " + QObject::tr("Change of %1:").arg(group->name) + "\n" + change_text);
            for (auto it = referenceMemos.constBegin(); it != referenceMemos.constEnd(); ++it) {
                rebindReference(Configs::dataManager->groupsRepo->GetGroup(it.key()), group->id, it.value());
            }
            if (showDiff && Configs::dataManager->settingsRepo->sub_show_change_popup) {
                // Manual refresh: surface the same diff in a popup, not just the log.
                const auto diffTitle = QObject::tr("Change of %1").arg(group->name);
                auto diffBody = change_text.trimmed();
                if (diffBody.isEmpty()) diffBody = QObject::tr("Nothing");
                runOnUiThread([diffTitle, diffBody] { MessageBoxScrollable(diffTitle, diffBody); });
            }
            // Auto selectors resolve their members from the group at build time,
            // so a refresh can invalidate one without ever touching the profile
            // itself. Hand over what changed and let the main window decide
            // whether a running selector has to be rebuilt.
            QStringList selectorArgs{Int2String(group->id)};
            for (int id : disturbed) selectorArgs << Int2String(id);
            MW_dialog_message(MwMessage::SubscriptionGroupChanged, selectorArgs);
            MW_dialog_message(MwMessage::SubscriptionFinished, {MwArg::Quiet});
        } else {
            Configs::dataManager->settingsRepo->imported_count = rawUpdater->updated_order.count();
            MW_dialog_message(MwMessage::SubscriptionFinished, {});
        }
    }
} // namespace Subscription

bool UI_update_all_groups_Updating = false;

// v2: a subscription with a schedule of its own is left out of the global sweep -
// otherwise two schedulers would rewrite the same group's contents under each
// other. Inside the `onlyAllowed` arm, exactly like skip_auto_update: that arm is
// the automatic sweep, and "Update all subscriptions" pressed by hand is a direct
// instruction that no per-group timer should refuse.
#define should_skip_group(g) (g == nullptr || g->url.isEmpty() || g->archive || \
                              (onlyAllowed && (g->skip_auto_update || g->HasOwnUpdateSchedule())))

void serialUpdateSubscription(const QList<int> &groupsTabOrder, int _order, bool onlyAllowed) {
    if (_order >= groupsTabOrder.size()) {
        UI_update_all_groups_Updating = false;
        return;
    }

    // calculate this group
    auto group = Configs::dataManager->groupsRepo->GetGroup(groupsTabOrder[_order]);
    if (group == nullptr || should_skip_group(group)) {
        serialUpdateSubscription(groupsTabOrder, _order + 1, onlyAllowed);
        return;
    }

    int nextOrder = _order + 1;
    while (nextOrder < groupsTabOrder.size()) {
        auto nextGid = groupsTabOrder[nextOrder];
        auto nextGroup = Configs::dataManager->groupsRepo->GetGroup(nextGid);
        if (!should_skip_group(nextGroup)) {
            break;
        }
        nextOrder += 1;
    }

    // Async update current group
    UI_update_all_groups_Updating = true;
    Subscription::groupUpdater->AsyncUpdate(group->url, group->id, [=] {
        serialUpdateSubscription(groupsTabOrder, nextOrder, onlyAllowed);
    });
}

void UI_update_all_groups(bool onlyAllowed) {
    if (UI_update_all_groups_Updating) {
        MW_show_log("The last subscription update has not exited.");
        return;
    }

    auto groupsTabOrder = Configs::dataManager->groupsRepo->GetGroupsTabOrder();
    serialUpdateSubscription(groupsTabOrder, 0, onlyAllowed);
}
