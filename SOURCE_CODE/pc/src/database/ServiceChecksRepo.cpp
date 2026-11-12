#include "include/database/ServiceChecksRepo.h"

#include "include/database/JsonPairs.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

namespace Configs {
    namespace {
        QString rulesToJson(const QList<CheckRule>& rules) {
            QJsonArray array;
            for (const auto& rule : rules) {
                QJsonObject obj;
                obj["match"] = rule.match;
                obj["value"] = rule.value;
                obj["header"] = rule.header;
                obj["verdict"] = rule.verdict;
                array.append(obj);
            }
            return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
        }

        QList<CheckRule> rulesFromJson(const QString& raw) {
            QList<CheckRule> rules;
            if (raw.isEmpty()) return rules;
            const auto doc = QJsonDocument::fromJson(raw.toUtf8());
            if (!doc.isArray()) return rules;
            for (const auto entry : doc.array()) {
                const auto obj = entry.toObject();
                CheckRule rule;
                rule.match = obj["match"].toString();
                rule.value = obj["value"].toString();
                rule.header = obj["header"].toString();
                rule.verdict = obj["verdict"].toString();
                // A rule with no match kind or no verdict decides nothing, and
                // keeping it would only slow every probe down.
                if (rule.match.isEmpty() || rule.verdict.isEmpty()) continue;
                rules.append(rule);
            }
            return rules;
        }

        // The shipped headers, except that a header the built-in ships empty
        // keeps whatever the user had put in it.
        //
        // Restoring a built-in is meant to undo edits to its rules, not to throw
        // away the API key that makes it work at all - and a check that comes
        // back keyless answers Unknown for everything, which looks exactly like
        // the restore having broken it.
        QList<HeaderPair> restoredHeaders(const QList<HeaderPair>& shipped,
                                          const QList<HeaderPair>& existing) {
            QList<HeaderPair> result;
            result.reserve(shipped.size());
            for (const auto& [name, value] : shipped) {
                if (!value.isEmpty()) {
                    result.append({name, value});
                    continue;
                }
                QString carried;
                for (const auto& [oldName, oldValue] : existing) {
                    if (oldName.compare(name, Qt::CaseInsensitive) != 0) continue;
                    carried = oldValue;
                    break;
                }
                result.append({name, carried});
            }
            return result;
        }
    } // namespace

    ServiceChecksRepo::ServiceChecksRepo(Database& database) : db(database) {
        createTables();
        seedBuiltins();
        repairKnownFalseRules();
        switchSessionChecksToBrowser();
    }

    void ServiceChecksRepo::repairKnownFalseRules() {
        // The one rule known to be false, whoever wrote it. "API_KEY_INVALID"
        // is Google's API frontend rejecting the key before the Gemini service -
        // and its region gate - is ever reached (see BuiltinAiStudio), so reading
        // it as Ok approves every server in every region. It is what the check
        // shipped with before 2026-08-19 and what a database carried over from
        // then still holds; on 2026-09-23 it was found back in a live check.
        //
        // Only the verdict of that rule changes. Everything else the user added
        // stays, and the check then answers "no verdict", which the pipeline now
        // stops on instead of passing everyone.
        for (const int id : GetAllCheckIds()) {
            auto check = GetCheck(id);
            if (check == nullptr) continue;
            bool repaired = false;
            for (auto& rule : check->rules) {
                if (rule.match != RuleMatch::BodyContains) continue;
                if (!rule.value.contains(QStringLiteral("API_KEY_INVALID"))) continue;
                if (rule.verdict != Verdict::Ok) continue;
                rule.verdict = Verdict::Unknown;
                repaired = true;
            }
            if (repaired) Save(check);
        }
    }

    void ServiceChecksRepo::createTables() const {
        db.exec(R"(
            CREATE TABLE IF NOT EXISTS service_checks (
                id INTEGER PRIMARY KEY,
                name TEXT NOT NULL DEFAULT '',
                builtin INTEGER NOT NULL DEFAULT 0,
                url TEXT NOT NULL DEFAULT '',
                method TEXT NOT NULL DEFAULT 'GET',
                headers_json TEXT NOT NULL DEFAULT '[]',
                rules_json TEXT NOT NULL DEFAULT '[]',
                default_verdict TEXT NOT NULL DEFAULT 'unknown',
                timeout_ms INTEGER NOT NULL DEFAULT 8000,
                created_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
                updated_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))
            )
        )");

        // Session credentials, added by migration so a database written before
        // they existed still opens.
        for (const char* column : {"auth_sapisid", "auth_origin", "body"}) {
            if (checksColumnExists(column)) continue;
            db.exec(std::string("ALTER TABLE service_checks ADD COLUMN ") + column +
                    " TEXT NOT NULL DEFAULT ''");
        }

        // Session from PHANTOM's own browser (BrowserSession). Remembered as
        // just added so the one-time switch-over in the constructor runs once.
        if (!checksColumnExists("browser_session")) {
            db.exec("ALTER TABLE service_checks ADD COLUMN browser_session INTEGER NOT NULL DEFAULT 0");
            browserSessionColumnAdded = true;
        }
    }

    void ServiceChecksRepo::switchSessionChecksToBrowser() {
        // The AI Studio session check existed before the browser session did,
        // filled with a pasted Cookie that dies within half an hour. On the
        // first start with the new column it moves to the browser's session;
        // after that the checkbox is the user's.
        if (!browserSessionColumnAdded) return;
        for (const int id : GetAllCheckIds()) {
            auto check = GetCheck(id);
            if (check == nullptr || check->browser_session) continue;
            if (QUrl(check->url).host().compare(QStringLiteral("alkalimakersuite-pa.clients6.google.com"),
                                                Qt::CaseInsensitive) != 0) {
                continue;
            }
            check->browser_session = true;
            Save(check);
        }
    }

    bool ServiceChecksRepo::checksColumnExists(const char* columnName) const {
        auto query = db.query("SELECT COUNT(*) FROM pragma_table_info('service_checks') WHERE name = ?",
                              std::string(columnName));
        return query && query->executeStep() && query->getColumn(0).getInt() > 0;
    }

    std::shared_ptr<ServiceCheck> ServiceChecksRepo::BuiltinAiStudio() {
        auto check = std::make_shared<ServiceCheck>();
        check->name = "Google AI Studio";
        check->builtin = true;
        check->url = "https://generativelanguage.googleapis.com/v1beta/models";
        check->method = "GET";

        // This check needs a real Gemini API key, and the reason is the whole
        // point of the check.
        //
        // It used to send a deliberately invalid key and read the resulting
        // "API_KEY_INVALID" as proof that the region was allowed. That reasoning
        // is wrong: Google validates the key at its API frontend, before the
        // request reaches the Gemini service at all, so an invalid key
        // short-circuits every service-level check - the location restriction
        // among them. Measured on 2026-08-19: a request carrying both a bogus
        // key and a model that does not exist still answers API_KEY_INVALID
        // rather than 404, and a request with no key at all answers 403
        // "unregistered callers". The region verdict was therefore unreachable,
        // and every server passed.
        //
        // Confirmed against a live exit the user knew AI Studio refused: the old
        // check called it ok.
        //
        // The key is safe to carry through an untrusted server. TLS terminates
        // at Google; a proxy in between sees only the host name and ciphertext.
        // It rides in a header rather than the query string so it stays out of
        // URLs that get logged and shown.
        check->headers = {{"x-goog-api-key", ""}};

        check->default_verdict = Verdict::Unknown;
        check->rules = {
            // First match wins, so the order is the logic.
            //
            // The region refusal comes first: a blocked reply can mention the
            // key as well, and being blocked is the more specific fact.
            {RuleMatch::BodyContains, "User location is not supported", "", Verdict::RegionBlocked},
            // A rejected or absent key says nothing whatsoever about the server.
            // Reading either as success is exactly the bug above, so both land
            // on Unknown - which survives the pipeline without vouching for
            // anyone, and shows up in the report as a probe that decided
            // nothing.
            {RuleMatch::BodyContains, "API_KEY_INVALID", "", Verdict::Unknown},
            {RuleMatch::BodyContains, "unregistered callers", "", Verdict::Unknown},
            // Being rate-limited is a fact about the key, not about the server
            // the request went through. Named explicitly so the report can say
            // "the quota ran out" instead of leaving a silent Unknown that reads
            // like a mystery - at pool scale this is the answer a sweep will
            // most often get once the first few hundred have gone through.
            {RuleMatch::BodyContains, "RESOURCE_EXHAUSTED", "", Verdict::Unknown},
            {RuleMatch::StatusEquals, "429", "", Verdict::Unknown},
            // Only a real model list proves the region was accepted.
            {RuleMatch::StatusEquals, "200", "", Verdict::Ok},
        };
        return check;
    }

    std::shared_ptr<ServiceCheck> ServiceChecksRepo::BuiltinAiStudioSession() {
        auto check = std::make_shared<ServiceCheck>();
        check->name = "Google AI Studio (session)";
        check->builtin = true;

        // The backend AI Studio talks to, and the one that produces the error a
        // blocked user actually sees in the browser console:
        //   Failed to load user preferences from backend
        //   RpcError: Region not supported.
        //
        // Measured on 2026-08-19: this endpoint answers an API key with 401
        // CREDENTIALS_MISSING - "API keys are not supported by this API,
        // expected OAuth2 access token" - and evaluates the region only once a
        // principal exists. So no keyed probe can ever reach the verdict; only a
        // session can. There is no public OAuth client for it either, which is
        // why the credential here is the browser's own.
        check->url = "https://alkalimakersuite-pa.clients6.google.com/$rpc/"
                     "google.internal.alkali.applications.makersuite.v1.MakerSuiteService/ListModels";
        check->method = "POST";
        // An empty argument list, which is what ListModels takes. Sending no
        // body at all makes the endpoint answer about the malformed request
        // instead of about the region.
        check->body = "[]";
        check->auth_origin = "https://aistudio.google.com";
        // The session comes from PHANTOM's own browser: a pasted Cookie dies
        // within about half an hour (see BrowserSession).
        check->browser_session = true;

        // Shaped after a real request the AI Studio page makes, so the only
        // thing left to fill in is the session itself.
        //
        // The api key is the one the page ships to every visitor in its own
        // HTML - a client identifier, not a secret, and the endpoint routes on
        // it. Quota lands on the account whose session travels alongside, so
        // this is doing what the browser does, not borrowing someone's budget.
        // If Google rotates it, copy the current one out of the page source.
        //
        // The account index is not always zero: a browser sitting on /u/4/ is on
        // its fifth signed-in account, and a probe sent with the wrong index
        // answers truthfully about a different account's region.
        check->headers = {
            {"Cookie", ""},
            {"X-Goog-Api-Key", "AIzaSyDdP816MREB3SkjZO04QXbjsigfcI0GWOs"},
            {"X-Goog-AuthUser", "0"},
            {"X-User-Agent", "grpc-web-javascript/0.1"},
            {"Content-Type", "application/json+protobuf"},
        };

        check->default_verdict = Verdict::Unknown;
        check->rules = {
            // The exact wording the backend returns, and the only thing here
            // that is evidence about the exit.
            {RuleMatch::BodyContains, "Region not supported", "", Verdict::RegionBlocked},
            // Everything below says the session is wrong or missing, which is a
            // fact about the credential, never about the server it travelled
            // through.
            {RuleMatch::BodyContains, "CREDENTIALS_MISSING", "", Verdict::Unknown},
            {RuleMatch::StatusEquals, "401", "", Verdict::Unknown},
            {RuleMatch::StatusEquals, "403", "", Verdict::Unknown},
            {RuleMatch::StatusEquals, "429", "", Verdict::Unknown},
            {RuleMatch::StatusEquals, "200", "", Verdict::Ok},
        };
        return check;
    }

    QList<std::shared_ptr<ServiceCheck>> ServiceChecksRepo::Builtins() {
        // A neutral starting point for services PHANTOM has no verified rules
        // for: it proves reachability only, and says so by leaving anything
        // else Unknown rather than guessing.
        auto reachable = std::make_shared<ServiceCheck>();
        reachable->name = "Reachable (HTTP 200)";
        reachable->builtin = true;
        reachable->url = "https://www.gstatic.com/generate_204";
        reachable->default_verdict = Verdict::Unknown;
        reachable->rules = {
            {RuleMatch::StatusEquals, "204", "", Verdict::Ok},
            {RuleMatch::StatusEquals, "200", "", Verdict::Ok},
        };

        return {BuiltinAiStudio(), BuiltinAiStudioSession(), reachable};
    }

    void ServiceChecksRepo::seedBuiltins() {
        // Per built-in rather than "seed only an empty table". A version that
        // ships a new built-in has to be able to deliver it to a database that
        // already has the older ones, otherwise the feature exists only for
        // people who install fresh - and the ones who most need a corrected
        // check are exactly the ones already carrying the broken one.
        //
        // Matched by name, and only ever added: an edited built-in keeps the
        // user's edits, and one already present is never overwritten behind
        // their back. Restoring the shipped rules stays a deliberate button.
        for (auto check : Builtins()) {
            auto existing = db.query("SELECT COUNT(*) FROM service_checks WHERE name = ?",
                                     check->name.toStdString());
            int count = 0;
            if (existing && existing->executeStep()) count = existing->getColumn(0).getInt();
            if (count > 0) continue;
            AddCheck(check);
        }
    }

    bool ServiceChecksRepo::RestoreBuiltin(int id) {
        auto check = GetCheck(id);
        if (check == nullptr || !check->builtin) return false;

        for (const auto& shipped : Builtins()) {
            // Matched by name because that is what identifies a built-in across
            // databases; ids are allocated per install.
            if (shipped->name != check->name) continue;
            check->url = shipped->url;
            check->method = shipped->method;
            check->headers = restoredHeaders(shipped->headers, check->headers);
            check->rules = shipped->rules;
            check->default_verdict = shipped->default_verdict;
            check->timeout_ms = shipped->timeout_ms;
            check->auth_origin = shipped->auth_origin;
            check->body = shipped->body;
            // Kept for the same reason as a filled-in header: restoring the
            // rules is not meant to sign the user out of the service.
            return Save(check);
        }
        return false;
    }

    std::shared_ptr<ServiceCheck> ServiceChecksRepo::NewCheck() {
        return std::make_shared<ServiceCheck>();
    }

    int ServiceChecksRepo::NewCheckID() const {
        auto query = db.query(
            "UPDATE entity_ids SET service_check_last_id = service_check_last_id + 1 RETURNING service_check_last_id");
        if (query && query->executeStep()) return query->getColumn(0).getInt();
        return 0;
    }

    bool ServiceChecksRepo::AddCheck(std::shared_ptr<ServiceCheck>& check) {
        if (check == nullptr) return false;
        std::lock_guard lock(mutex);
        const int newId = NewCheckID();
        check->id = newId;
        memMap[newId] = check;
        saveToDatabase(check.get(), newId);
        return true;
    }

    void ServiceChecksRepo::saveToDatabase(const ServiceCheck* check, int id) const {
        db.exec(R"(
            INSERT INTO service_checks
            (id, name, builtin, url, method, headers_json, rules_json, default_verdict, timeout_ms,
             auth_sapisid, auth_origin, body, browser_session)
            VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
            ON CONFLICT(id) DO UPDATE SET
                name = excluded.name, builtin = excluded.builtin, url = excluded.url,
                method = excluded.method, headers_json = excluded.headers_json,
                rules_json = excluded.rules_json, default_verdict = excluded.default_verdict,
                timeout_ms = excluded.timeout_ms,
                auth_sapisid = excluded.auth_sapisid, auth_origin = excluded.auth_origin,
                body = excluded.body, browser_session = excluded.browser_session,
                updated_at = strftime('%s', 'now')
        )",
                id,
                check->name.toStdString(),
                check->builtin ? 1 : 0,
                check->url.toStdString(),
                check->method.toStdString(),
                PairsToJson(check->headers).toStdString(),
                rulesToJson(check->rules).toStdString(),
                check->default_verdict.toStdString(),
                check->timeout_ms,
                check->auth_sapisid.toStdString(),
                check->auth_origin.toStdString(),
                check->body.toStdString(),
                check->browser_session ? 1 : 0);
    }

    std::shared_ptr<ServiceCheck> ServiceChecksRepo::loadFromDatabase(int id) const {
        auto query = db.query(R"(
            SELECT id, name, builtin, url, method, headers_json, rules_json, default_verdict, timeout_ms,
                   auth_sapisid, auth_origin, body, browser_session
            FROM service_checks WHERE id = ?
        )",
                              id);
        if (!query || !query->executeStep()) return nullptr;

        auto check = std::make_shared<ServiceCheck>();
        check->id = query->getColumn(0).getInt();
        check->name = QString::fromStdString(query->getColumn(1).getText());
        check->builtin = query->getColumn(2).getInt() != 0;
        check->url = QString::fromStdString(query->getColumn(3).getText());
        check->method = QString::fromStdString(query->getColumn(4).getText());
        check->headers = PairsFromJson(QString::fromStdString(query->getColumn(5).getText()));
        check->rules = rulesFromJson(QString::fromStdString(query->getColumn(6).getText()));
        check->default_verdict = QString::fromStdString(query->getColumn(7).getText());
        check->timeout_ms = query->getColumn(8).getInt();
        check->auth_sapisid = QString::fromStdString(query->getColumn(9).getText());
        check->auth_origin = QString::fromStdString(query->getColumn(10).getText());
        check->body = QString::fromStdString(query->getColumn(11).getText());
        check->browser_session = query->getColumn(12).getInt() != 0;
        return check;
    }

    std::shared_ptr<ServiceCheck> ServiceChecksRepo::GetCheck(int id) const {
        if (id < 0) return nullptr;
        std::lock_guard lock(mutex);
        if (const auto cached = memMap.find(id); cached != memMap.end()) return cached->second;
        auto check = loadFromDatabase(id);
        if (check != nullptr) memMap[id] = check;
        return check;
    }

    bool ServiceChecksRepo::DeleteCheck(int id) {
        std::lock_guard lock(mutex);
        auto check = memMap.count(id) ? memMap[id] : loadFromDatabase(id);
        // Deleting a built-in would only invite the next upgrade to restore it,
        // so the copy-and-edit route is the supported one.
        if (check == nullptr || check->builtin) return false;
        memMap.erase(id);
        db.exec("DELETE FROM service_checks WHERE id = ?", id);
        return true;
    }

    QList<int> ServiceChecksRepo::GetAllCheckIds() const {
        std::lock_guard lock(mutex);
        QList<int> ids;
        auto query = db.query("SELECT id FROM service_checks ORDER BY id");
        if (!query) return ids;
        while (query->executeStep()) ids.append(query->getColumn(0).getInt());
        return ids;
    }

    int ServiceChecksRepo::BuiltinAiStudioID() const {
        std::lock_guard lock(mutex);
        // Matched by name rather than by a fixed id: the seed runs once, and a
        // database carried over from an older build may number it differently.
        auto query = db.query("SELECT id FROM service_checks WHERE builtin = 1 AND name = ? ORDER BY id LIMIT 1",
                              BuiltinAiStudio()->name.toStdString());
        if (query && query->executeStep()) return query->getColumn(0).getInt();
        return -1;
    }

    bool ServiceChecksRepo::Save(const std::shared_ptr<ServiceCheck>& check) {
        if (check == nullptr || check->id < 0) return false;
        std::lock_guard lock(mutex);
        memMap[check->id] = check;
        saveToDatabase(check.get(), check->id);
        return true;
    }
} // namespace Configs
