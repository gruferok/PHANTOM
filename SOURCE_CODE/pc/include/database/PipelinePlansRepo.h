#pragma once

#include "Database.h"
#include "include/database/entities/PipelinePlan.h"

#include <QList>
#include <map>
#include <memory>
#include <mutex>

namespace Configs {
    // Stores the test-pipeline recipes. One plan normally serves several
    // subscriptions, which is why plans are their own entity rather than
    // columns on `groups`.
    class PipelinePlansRepo {
    private:
        Database& db;
        mutable std::mutex mutex;
        mutable std::map<int, std::shared_ptr<PipelinePlan>> memMap;

        void createTables() const;
        void seedDefault(const QList<int>& defaultServiceCheckIDs);
        void saveToDatabase(const PipelinePlan* plan, int id) const;
        std::shared_ptr<PipelinePlan> loadFromDatabase(int id) const;
        int NewPlanID() const;
        bool plansColumnExists(const char* columnName) const;
        // Leaves the flag on `id` alone and takes it off every other plan, in
        // the database and in whatever is already loaded. Caller holds the lock.
        void clearOtherDefaults(int id) const;

    public:
        // `defaultServiceCheckIDs` seeds the service-check stage of the shipped
        // plan. Passed in rather than looked up here so this repository keeps
        // knowing nothing about the check registry.
        explicit PipelinePlansRepo(Database& database, const QList<int>& defaultServiceCheckIDs = {});

        [[nodiscard]] static std::shared_ptr<PipelinePlan> NewPlan();

        bool AddPlan(std::shared_ptr<PipelinePlan>& plan);

        std::shared_ptr<PipelinePlan> GetPlan(int id) const;

        // Falls back to the default plan when `id` names nothing, so a
        // subscription pointing at a deleted plan still runs instead of
        // silently doing nothing.
        std::shared_ptr<PipelinePlan> GetPlanOrDefault(int id) const;

        // The plan a group left on "Default plan" runs: the one carrying the
        // flag, or - in a database written before the flag existed - the
        // lowest-numbered one, which is what the old rule meant. -1 when there
        // are no plans at all.
        [[nodiscard]] int DefaultPlanID() const;

        // Makes `id` the default and takes the flag off every other plan.
        void SetDefaultPlan(int id);

        void DeletePlan(int id);

        [[nodiscard]] QList<int> GetAllPlanIds() const;

        bool Save(const std::shared_ptr<PipelinePlan>& plan);
    };
} // namespace Configs
