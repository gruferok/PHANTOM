#pragma once

#include "Database.h"
#include "include/database/entities/ServiceCheck.h"

#include <QList>
#include <map>
#include <memory>
#include <mutex>

namespace Configs {
    // Registry of service-reachability probes. A check is data, so adding a new
    // service - or repairing one whose provider reworded its error - never
    // requires a new build.
    class ServiceChecksRepo {
    private:
        Database& db;
        mutable std::mutex mutex;
        mutable std::map<int, std::shared_ptr<ServiceCheck>> memMap;

        void createTables() const;
        // True if the service_checks table already has the given column, so a
        // database written before a column existed still opens.
        [[nodiscard]] bool checksColumnExists(const char* columnName) const;
        void seedBuiltins();
        // Rewrites the verdict of rules known to approve everyone. Runs on every
        // start, so a rule typed back in by hand is caught again.
        void repairKnownFalseRules();
        // One-time: a database that just got the browser_session column switches its
        // AI Studio session check (host alkalimakersuite-pa.clients6.google.com) over.
        void switchSessionChecksToBrowser();
        mutable bool browserSessionColumnAdded = false;
        void saveToDatabase(const ServiceCheck* check, int id) const;
        std::shared_ptr<ServiceCheck> loadFromDatabase(int id) const;
        int NewCheckID() const;

    public:
        explicit ServiceChecksRepo(Database& database);

        [[nodiscard]] static std::shared_ptr<ServiceCheck> NewCheck();

        bool AddCheck(std::shared_ptr<ServiceCheck>& check);

        std::shared_ptr<ServiceCheck> GetCheck(int id) const;

        // Built-ins refuse deletion; returns false when the check is one.
        bool DeleteCheck(int id);

        [[nodiscard]] QList<int> GetAllCheckIds() const;

        bool Save(const std::shared_ptr<ServiceCheck>& check);

        // The probe PHANTOM ships for Google AI Studio, verified against the
        // live endpoint. Exposed so tests and the UI can describe it without
        // duplicating the rules.
        [[nodiscard]] static std::shared_ptr<ServiceCheck> BuiltinAiStudio();

        // The same question asked of the backend AI Studio itself calls, using a
        // browser session instead of an API key. Answers for the product rather
        // than for the Gemini API, which are two separate gates.
        [[nodiscard]] static std::shared_ptr<ServiceCheck> BuiltinAiStudioSession();

        // Every check PHANTOM ships, as shipped. One list so that seeding a new
        // database and restoring an edited built-in cannot drift apart.
        [[nodiscard]] static QList<std::shared_ptr<ServiceCheck>> Builtins();

        // Puts a built-in check's shipped rules, URL and verdicts back, keeping
        // its id and name. Editing a built-in is allowed and useful - the rules
        // are data precisely so a reworded error can be repaired without a new
        // build - but an edit that removes the rule matching a *working* answer
        // leaves a check that can only ever reject, and looks no different in
        // the table. This is the way back.
        bool RestoreBuiltin(int id);

        // Id of the seeded AI Studio probe, or -1 when the user deleted the
        // copy that replaced it. Lets a fresh plan point at a real check
        // instead of shipping a stage that is enabled but checks nothing.
        [[nodiscard]] int BuiltinAiStudioID() const;
    };
} // namespace Configs
