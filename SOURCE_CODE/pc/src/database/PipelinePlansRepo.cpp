#include "include/database/PipelinePlansRepo.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace Configs {
    namespace {
        QString stagesToJson(const QList<PlanStage>& stages) {
            QJsonArray array;
            for (const auto& stage : stages) {
                QJsonObject obj;
                obj["type"] = stage.type;
                obj["enabled"] = stage.enabled;
                obj["params"] = stage.params;
                array.append(obj);
            }
            return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
        }

        QList<PlanStage> stagesFromJson(const QString& raw) {
            QList<PlanStage> stages;
            if (raw.isEmpty()) return stages;
            const auto doc = QJsonDocument::fromJson(raw.toUtf8());
            if (!doc.isArray()) return stages;
            for (const auto entry : doc.array()) {
                const auto obj = entry.toObject();
                PlanStage stage;
                stage.type = obj["type"].toString();
                if (stage.type.isEmpty()) continue;
                // Absent means enabled: a plan hand-written without the flag
                // should run its steps, not skip them.
                stage.enabled = obj["enabled"].toBool(true);
                stage.params = obj["params"].toObject();
                stages.append(stage);
            }
            return stages;
        }
    } // namespace

    PipelinePlansRepo::PipelinePlansRepo(Database& database, const QList<int>& defaultServiceCheckIDs)
        : db(database) {
        createTables();
        seedDefault(defaultServiceCheckIDs);
    }

    void PipelinePlansRepo::createTables() const {
        db.exec(R"(
            CREATE TABLE IF NOT EXISTS pipeline_plans (
                id INTEGER PRIMARY KEY,
                name TEXT NOT NULL DEFAULT '',
                stages_json TEXT NOT NULL DEFAULT '[]',
                delete_rejected INTEGER NOT NULL DEFAULT 0,
                created_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now')),
                updated_at INTEGER NOT NULL DEFAULT (strftime('%s', 'now'))
            )
        )");

        // Added later, so a database written by an earlier build still opens.
        // Nothing is marked here: an existing database gets its default from
        // the old rule (lowest id) until the user picks one, which is what
        // DefaultPlanID falls back to.
        if (!plansColumnExists("is_default"))
            db.exec("ALTER TABLE pipeline_plans ADD COLUMN is_default INTEGER NOT NULL DEFAULT 0");

        // v2: when rejects are filed, and whether they are also banned in their
        // subscription. Both default to the behaviour that came before them, so a
        // plan written by an earlier build keeps doing exactly what it did.
        if (!plansColumnExists("reject_timing"))
            db.exec("ALTER TABLE pipeline_plans ADD COLUMN reject_timing TEXT NOT NULL DEFAULT 'end'");
        if (!plansColumnExists("blacklist_rejected"))
            db.exec("ALTER TABLE pipeline_plans ADD COLUMN blacklist_rejected INTEGER NOT NULL DEFAULT 0");
    }

    bool PipelinePlansRepo::plansColumnExists(const char* columnName) const {
        auto pragma = db.query("PRAGMA table_info(pipeline_plans)");
        if (!pragma) return false;
        while (pragma->executeStep()) {
            if (pragma->getColumn(1).getText() == std::string(columnName)) return true;
        }
        return false;
    }

    void PipelinePlansRepo::seedDefault(const QList<int>& defaultServiceCheckIDs) {
        auto existing = db.query("SELECT COUNT(*) FROM pipeline_plans");
        int count = 0;
        if (existing && existing->executeStep()) count = existing->getColumn(0).getInt();
        if (count > 0) return;

        auto plan = std::make_shared<PipelinePlan>(PipelinePlan::Default(defaultServiceCheckIDs));
        // The only plan there is, so it is also the one a group left on
        // "Default plan" runs.
        plan->is_default = true;
        AddPlan(plan);
    }

    std::shared_ptr<PipelinePlan> PipelinePlansRepo::NewPlan() {
        return std::make_shared<PipelinePlan>();
    }

    int PipelinePlansRepo::NewPlanID() const {
        auto query = db.query(
            "UPDATE entity_ids SET pipeline_plan_last_id = pipeline_plan_last_id + 1 RETURNING pipeline_plan_last_id");
        if (query && query->executeStep()) return query->getColumn(0).getInt();
        return 0;
    }

    bool PipelinePlansRepo::AddPlan(std::shared_ptr<PipelinePlan>& plan) {
        if (plan == nullptr) return false;
        std::lock_guard lock(mutex);
        const int newId = NewPlanID();
        plan->id = newId;
        memMap[newId] = plan;
        saveToDatabase(plan.get(), newId);
        if (plan->is_default) clearOtherDefaults(newId);
        return true;
    }

    void PipelinePlansRepo::saveToDatabase(const PipelinePlan* plan, int id) const {
        db.exec(R"(
            INSERT INTO pipeline_plans (id, name, stages_json, delete_rejected, is_default,
                                        reject_timing, blacklist_rejected)
            VALUES (?, ?, ?, ?, ?, ?, ?)
            ON CONFLICT(id) DO UPDATE SET
                name = excluded.name, stages_json = excluded.stages_json,
                delete_rejected = excluded.delete_rejected,
                is_default = excluded.is_default,
                reject_timing = excluded.reject_timing,
                blacklist_rejected = excluded.blacklist_rejected,
                updated_at = strftime('%s', 'now')
        )",
                id,
                plan->name.toStdString(),
                stagesToJson(plan->stages).toStdString(),
                plan->delete_rejected ? 1 : 0,
                plan->is_default ? 1 : 0,
                // v2
                RejectTiming::Sanitise(plan->reject_timing).toStdString(),
                plan->blacklist_rejected ? 1 : 0);
    }

    void PipelinePlansRepo::clearOtherDefaults(int id) const {
        db.exec("UPDATE pipeline_plans SET is_default = 0 WHERE id <> ?", id);
        // Anything already loaded holds its own copy of the flag, and the
        // editor reads those rather than the table.
        for (const auto& [planID, plan]: memMap) {
            if (plan != nullptr && planID != id) plan->is_default = false;
        }
    }

    std::shared_ptr<PipelinePlan> PipelinePlansRepo::loadFromDatabase(int id) const {
        auto query = db.query(
            "SELECT id, name, stages_json, delete_rejected, is_default, reject_timing, blacklist_rejected "
            "FROM pipeline_plans WHERE id = ?",
            id);
        if (!query || !query->executeStep()) return nullptr;

        auto plan = std::make_shared<PipelinePlan>();
        plan->id = query->getColumn(0).getInt();
        plan->name = QString::fromStdString(query->getColumn(1).getText());
        plan->stages = stagesFromJson(QString::fromStdString(query->getColumn(2).getText()));
        plan->delete_rejected = query->getColumn(3).getInt() != 0;
        plan->is_default = query->getColumn(4).getInt() != 0;
        // v2
        plan->reject_timing = RejectTiming::Sanitise(QString::fromStdString(query->getColumn(5).getText()));
        plan->blacklist_rejected = query->getColumn(6).getInt() != 0;
        return plan;
    }

    std::shared_ptr<PipelinePlan> PipelinePlansRepo::GetPlan(int id) const {
        if (id < 0) return nullptr;
        std::lock_guard lock(mutex);
        if (const auto cached = memMap.find(id); cached != memMap.end()) return cached->second;
        auto plan = loadFromDatabase(id);
        if (plan != nullptr) memMap[id] = plan;
        return plan;
    }

    std::shared_ptr<PipelinePlan> PipelinePlansRepo::GetPlanOrDefault(int id) const {
        if (auto plan = GetPlan(id); plan != nullptr) return plan;
        return GetPlan(DefaultPlanID());
    }

    int PipelinePlansRepo::DefaultPlanID() const {
        {
            std::lock_guard lock(mutex);
            auto query = db.query("SELECT id FROM pipeline_plans WHERE is_default <> 0 ORDER BY id LIMIT 1");
            if (query && query->executeStep()) return query->getColumn(0).getInt();
        }
        // No plan carries the flag: a database written before it existed. The
        // old rule was the lowest id, and changing what runs behind the user's
        // back would be worse than keeping it.
        const auto ids = GetAllPlanIds();
        return ids.isEmpty() ? -1 : ids.first();
    }

    void PipelinePlansRepo::SetDefaultPlan(int id) {
        auto plan = GetPlan(id);
        if (plan == nullptr) return;
        std::lock_guard lock(mutex);
        plan->is_default = true;
        saveToDatabase(plan.get(), id);
        clearOtherDefaults(id);
    }

    void PipelinePlansRepo::DeletePlan(int id) {
        std::lock_guard lock(mutex);
        memMap.erase(id);
        db.exec("DELETE FROM pipeline_plans WHERE id = ?", id);
        // Subscriptions naming a deleted plan fall back to the default rather
        // than to a dangling id.
        db.exec("UPDATE groups SET pipeline_plan_id = -1 WHERE pipeline_plan_id = ?", id);
    }

    QList<int> PipelinePlansRepo::GetAllPlanIds() const {
        std::lock_guard lock(mutex);
        QList<int> ids;
        auto query = db.query("SELECT id FROM pipeline_plans ORDER BY id");
        if (!query) return ids;
        while (query->executeStep()) ids.append(query->getColumn(0).getInt());
        return ids;
    }

    bool PipelinePlansRepo::Save(const std::shared_ptr<PipelinePlan>& plan) {
        if (plan == nullptr || plan->id < 0) return false;
        std::lock_guard lock(mutex);
        memMap[plan->id] = plan;
        saveToDatabase(plan.get(), plan->id);
        // Exactly one plan carries the flag; saving one that claims it takes it
        // off the rest rather than leaving two claiming to be the default.
        if (plan->is_default) clearOtherDefaults(plan->id);
        return true;
    }
} // namespace Configs
