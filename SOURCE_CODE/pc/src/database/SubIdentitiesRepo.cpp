#include "include/database/SubIdentitiesRepo.h"

#include "include/database/JsonPairs.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QUuid>

namespace Configs {
    namespace {
        QString fieldToJson(const IdentityField& field) {
            QJsonObject obj;
            obj["mode"] = static_cast<int>(field.mode);
            obj["value"] = field.value;
            return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
        }

        IdentityField fieldFromJson(const QString& raw) {
            IdentityField field;
            if (raw.isEmpty()) return field;
            const auto doc = QJsonDocument::fromJson(raw.toUtf8());
            if (!doc.isObject()) return field;
            const auto obj = doc.object();
            const int mode = obj["mode"].toInt(static_cast<int>(FieldMode::Inherit));
            // An out-of-range mode from a hand-edited database must not become a
            // silently different behaviour: fall back to inheriting.
            field.mode = (mode >= 0 && mode <= static_cast<int>(FieldMode::Custom))
                             ? static_cast<FieldMode>(mode)
                             : FieldMode::Inherit;
            field.value = obj["value"].toString();
            return field;
        }

        QString randomHex(int digits) {
            QString out;
            out.reserve(digits);
            for (int i = 0; i < digits; ++i) {
                out.append(QString::number(QRandomGenerator::global()->bounded(16), 16));
            }
            return out;
        }

        // A 15-digit IMEI whose last digit is the Luhn check of the first 14.
        // Panels that bother to check the digit would reject a purely random
        // string, which would look like a broken client rather than a new one.
        QString randomImei() {
            QString digits;
            digits.reserve(15);
            for (int i = 0; i < 14; ++i) {
                digits.append(QString::number(QRandomGenerator::global()->bounded(10)));
            }
            int sum = 0;
            for (int i = 0; i < 14; ++i) {
                int digit = digits.at(13 - i).digitValue();
                if (i % 2 == 0) {
                    digit *= 2;
                    if (digit > 9) digit -= 9;
                }
                sum += digit;
            }
            digits.append(QString::number((10 - (sum % 10)) % 10));
            return digits;
        }
    } // namespace

    SubIdentitiesRepo::SubIdentitiesRepo(Database& database) : db(database) {
        createTables();
        seedPresets();
    }

    void SubIdentitiesRepo::createTables() const {
        db.exec(R"(
            CREATE TABLE IF NOT EXISTS sub_identities (
                id INTEGER PRIMARY KEY,
                name TEXT NOT NULL DEFAULT '',
                preset TEXT NOT NULL DEFAULT '',
                user_agent_json TEXT NOT NULL DEFAULT '',
                hwid_json TEXT NOT NULL DEFAULT '',
                os_json TEXT NOT NULL DEFAULT '',
                os_version_json TEXT NOT NULL DEFAULT '',
                model_json TEXT NOT NULL DEFAULT '',
                extra_headers_json TEXT NOT NULL DEFAULT '[]',
                url_params_json TEXT NOT NULL DEFAULT '[]',
                created_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
                updated_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))
            )
        )");
    }

    QList<SubIdentitiesRepo::Preset> SubIdentitiesRepo::Presets() {
        // Best-effort User-Agent strings for the clients panels most often
        // allow-list. They are stored as ordinary editable identities the first
        // time PHANTOM runs, so a string that drifts is corrected in the UI
        // rather than by waiting for a release.
        return {
            {"happ", "Happ", "Happ/2.11.0"},
            {"hiddify", "Hiddify", "Hiddify/2.5.7"},
            {"v2rayng", "v2rayNG", "v2rayNG/1.9.16"},
            // Unversioned on purpose: v2RayTun sends the app version in
            // X-App-Version and keeps the User-Agent constant across releases.
            {"v2raytun", "v2RayTun", "v2raytun/android"},
            {"streisand", "Streisand", "Streisand/1.6.0"},
            {"nekobox", "NekoBox", "NekoBox/1.3.9"},
            {"clash-meta", "Clash Meta", "ClashMetaForAndroid/2.11.7.Meta"},
            {"sing-box", "sing-box", "sing-box/1.13.16"},
        };
    }

    void SubIdentitiesRepo::seedPresets() {
        auto existing = db.query("SELECT COUNT(*) FROM sub_identities");
        int count = 0;
        if (existing && existing->executeStep()) count = existing->getColumn(0).getInt();
        // Seed once. Re-seeding on every start would resurrect presets the user
        // deliberately deleted.
        if (count > 0) return;

        for (const auto& preset : Presets()) {
            auto identity = NewIdentity();
            identity->name = QString::fromUtf8(preset.name);
            identity->preset = QString::fromUtf8(preset.key);
            identity->user_agent = {FieldMode::Custom, QString::fromUtf8(preset.userAgent)};
            AddIdentity(identity);
        }
    }

    std::shared_ptr<SubIdentity> SubIdentitiesRepo::NewIdentity() {
        return std::make_shared<SubIdentity>();
    }

    int SubIdentitiesRepo::NewIdentityID() const {
        auto query = db.query(
            "UPDATE entity_ids SET sub_identity_last_id = sub_identity_last_id + 1 RETURNING sub_identity_last_id");
        if (query && query->executeStep()) return query->getColumn(0).getInt();
        return 0;
    }

    bool SubIdentitiesRepo::AddIdentity(std::shared_ptr<SubIdentity>& identity) {
        if (identity == nullptr) return false;
        std::lock_guard lock(mutex);
        const int newId = NewIdentityID();
        identity->id = newId;
        memMap[newId] = identity;
        saveToDatabase(identity.get(), newId);
        return true;
    }

    void SubIdentitiesRepo::saveToDatabase(const SubIdentity* identity, int id) const {
        db.exec(R"(
            INSERT INTO sub_identities
            (id, name, preset, user_agent_json, hwid_json, os_json, os_version_json, model_json,
             extra_headers_json, url_params_json)
            VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
            ON CONFLICT(id) DO UPDATE SET
                name = excluded.name, preset = excluded.preset,
                user_agent_json = excluded.user_agent_json, hwid_json = excluded.hwid_json,
                os_json = excluded.os_json, os_version_json = excluded.os_version_json,
                model_json = excluded.model_json,
                extra_headers_json = excluded.extra_headers_json,
                url_params_json = excluded.url_params_json,
                updated_at = strftime('%s', 'now')
        )",
                id,
                identity->name.toStdString(),
                identity->preset.toStdString(),
                fieldToJson(identity->user_agent).toStdString(),
                fieldToJson(identity->hwid).toStdString(),
                fieldToJson(identity->os).toStdString(),
                fieldToJson(identity->os_version).toStdString(),
                fieldToJson(identity->model).toStdString(),
                PairsToJson(identity->extra_headers).toStdString(),
                PairsToJson(identity->url_params).toStdString());
    }

    std::shared_ptr<SubIdentity> SubIdentitiesRepo::loadFromDatabase(int id) const {
        auto query = db.query(R"(
            SELECT id, name, preset, user_agent_json, hwid_json, os_json, os_version_json, model_json,
                   extra_headers_json, url_params_json
            FROM sub_identities WHERE id = ?
        )",
                              id);
        if (!query || !query->executeStep()) return nullptr;

        auto identity = std::make_shared<SubIdentity>();
        identity->id = query->getColumn(0).getInt();
        identity->name = QString::fromStdString(query->getColumn(1).getText());
        identity->preset = QString::fromStdString(query->getColumn(2).getText());
        identity->user_agent = fieldFromJson(QString::fromStdString(query->getColumn(3).getText()));
        identity->hwid = fieldFromJson(QString::fromStdString(query->getColumn(4).getText()));
        identity->os = fieldFromJson(QString::fromStdString(query->getColumn(5).getText()));
        identity->os_version = fieldFromJson(QString::fromStdString(query->getColumn(6).getText()));
        identity->model = fieldFromJson(QString::fromStdString(query->getColumn(7).getText()));
        identity->extra_headers = PairsFromJson(QString::fromStdString(query->getColumn(8).getText()));
        identity->url_params = PairsFromJson(QString::fromStdString(query->getColumn(9).getText()));
        return identity;
    }

    std::shared_ptr<SubIdentity> SubIdentitiesRepo::GetIdentity(int id) const {
        if (id < 0) return nullptr;
        std::lock_guard lock(mutex);
        if (const auto cached = memMap.find(id); cached != memMap.end()) return cached->second;
        auto identity = loadFromDatabase(id);
        if (identity != nullptr) memMap[id] = identity;
        return identity;
    }

    void SubIdentitiesRepo::DeleteIdentity(int id) {
        std::lock_guard lock(mutex);
        memMap.erase(id);
        db.exec("DELETE FROM sub_identities WHERE id = ?", id);
        // Subscriptions pointing at a deleted identity fall back to the global
        // defaults rather than to a dangling id.
        db.exec("UPDATE groups SET identity_id = -1 WHERE identity_id = ?", id);
    }

    QList<int> SubIdentitiesRepo::GetAllIdentityIds() const {
        std::lock_guard lock(mutex);
        QList<int> ids;
        auto query = db.query("SELECT id FROM sub_identities ORDER BY id");
        if (!query) return ids;
        while (query->executeStep()) ids.append(query->getColumn(0).getInt());
        return ids;
    }

    bool SubIdentitiesRepo::Save(const std::shared_ptr<SubIdentity>& identity) {
        if (identity == nullptr || identity->id < 0) return false;
        std::lock_guard lock(mutex);
        memMap[identity->id] = identity;
        saveToDatabase(identity.get(), identity->id);
        return true;
    }

    QString SubIdentitiesRepo::GenerateHwid(const QString& shape) {
        if (shape == "android") return randomHex(16);
        if (shape == "imei") return randomImei();
        return QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
} // namespace Configs
