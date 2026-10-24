#pragma once

#include "include/database/entities/SubIdentity.h" // HeaderPair

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QString>

namespace Configs {
    // Name/value lists are stored the same way by every PHANTOM repository.
    // Shared rather than copied because two repositories serialising the same
    // shape differently would corrupt data without ever failing loudly.

    inline QString PairsToJson(const QList<HeaderPair>& pairs) {
        QJsonArray array;
        for (const auto& [name, value] : pairs) {
            QJsonObject obj;
            obj["name"] = name;
            obj["value"] = value;
            array.append(obj);
        }
        return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
    }

    inline QList<HeaderPair> PairsFromJson(const QString& raw) {
        QList<HeaderPair> pairs;
        if (raw.isEmpty()) return pairs;
        const auto doc = QJsonDocument::fromJson(raw.toUtf8());
        if (!doc.isArray()) return pairs;
        for (const auto entry : doc.array()) {
            const auto obj = entry.toObject();
            const auto name = obj["name"].toString();
            // A nameless pair cannot become a header or a query item, and
            // keeping it would only produce a malformed request later.
            if (name.isEmpty()) continue;
            pairs.append({name, obj["value"].toString()});
        }
        return pairs;
    }
} // namespace Configs
