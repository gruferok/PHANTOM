#include "include/database/entities/SubIdentity.h"

namespace Configs {
    namespace {
        // Resolves one field against its global fallback.
        // Returns false when nothing should be sent for it.
        bool resolveField(const IdentityField& field, const QString& inherited, QString& out) {
            switch (field.mode) {
                case FieldMode::Omit:
                    return false;
                case FieldMode::Custom:
                    out = field.value;
                    break;
                case FieldMode::Inherit:
                default:
                    out = inherited;
                    break;
            }
            return !out.isEmpty() && SubIdentity::IsSafeHeaderValue(out);
        }

        void appendHeader(ResolvedIdentity& resolved, const char* name, const QString& value) {
            if (value.isEmpty()) return;
            resolved.headers.append({QByteArray(name), value.toUtf8()});
        }
    } // namespace

    bool SubIdentity::IsSafeHeaderValue(const QString& value) {
        if (value.length() >= kMaxValueLength) return false;
        return !value.contains(QLatin1Char('\n')) && !value.contains(QLatin1Char('\r'));
    }

    bool SubIdentity::IsSafeHeaderName(const QString& name) {
        if (name.isEmpty() || name.length() >= kMaxValueLength) return false;
        // RFC 9110 token characters, minus the ones no panel has ever needed.
        for (const QChar c : name) {
            const bool ok = c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_');
            if (!ok) return false;
        }
        return true;
    }

    ResolvedIdentity SubIdentity::ResolveDefaults(const IdentityDefaults& defaults) {
        ResolvedIdentity resolved;
        resolved.userAgent = defaults.userAgent;
        if (!defaults.sendDeviceHeaders) return resolved;

        appendHeader(resolved, "x-hwid", defaults.hwid);
        appendHeader(resolved, "x-device-os", defaults.os);
        appendHeader(resolved, "x-ver-os", defaults.osVersion);
        appendHeader(resolved, "x-device-model", defaults.model);
        return resolved;
    }

    ResolvedIdentity SubIdentity::Resolve(const IdentityDefaults& defaults) const {
        ResolvedIdentity resolved;

        QString agent;
        if (resolveField(user_agent, defaults.userAgent, agent)) {
            resolved.userAgent = agent;
        }

        // An identity that names device values sends them even when the global
        // switch is off: choosing a persona for this subscription is a more
        // specific instruction than the application-wide default.
        const auto deviceField = [&](const IdentityField& field, const QString& inherited, const char* header) {
            QString value;
            const bool inheriting = field.mode == FieldMode::Inherit;
            if (inheriting && !defaults.sendDeviceHeaders) return;
            if (resolveField(field, inherited, value)) appendHeader(resolved, header, value);
        };

        deviceField(hwid, defaults.hwid, "x-hwid");
        deviceField(os, defaults.os, "x-device-os");
        deviceField(os_version, defaults.osVersion, "x-ver-os");
        deviceField(model, defaults.model, "x-device-model");

        for (const auto& [name, value] : extra_headers) {
            if (!IsSafeHeaderName(name) || !IsSafeHeaderValue(value)) continue;
            resolved.headers.append({name.toUtf8(), value.toUtf8()});
        }

        for (const auto& [name, value] : url_params) {
            if (name.isEmpty() || !IsSafeHeaderValue(name) || !IsSafeHeaderValue(value)) continue;
            resolved.urlParams.append({name, value});
        }

        return resolved;
    }
} // namespace Configs
