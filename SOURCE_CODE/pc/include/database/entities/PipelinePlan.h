#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

namespace Configs {
    // v2: the three moments a run may file what it rejected. Spelled out here so
    // the runner, the repository and the editor all compare against one set of
    // strings rather than three copies of three literals.
    namespace RejectTiming {
        inline const QString End = QStringLiteral("end");
        inline const QString Stage = QStringLiteral("stage");
        inline const QString Immediate = QStringLiteral("immediate");

        // Anything unrecognised - a plan from a newer build, a hand-edited row -
        // reads as "end", the one mode that cannot lose anything.
        [[nodiscard]] inline QString Sanitise(const QString& raw) {
            if (raw == Stage || raw == Immediate) return raw;
            return End;
        }
    } // namespace RejectTiming

    // One step of a plan: which stage, whether it runs, and its settings.
    struct PlanStage {
        QString type;
        bool enabled = true;
        // Stage-specific settings, handed to the stage untouched. Keeping them
        // opaque here is what lets a new stage add settings without the plan,
        // the repository or the runner learning anything about them.
        QJsonObject params;
    };

    // An ordered filtering recipe a subscription can point at. Plans are shared:
    // several subscriptions normally want the same treatment, and duplicating
    // the steps per group is how they end up quietly diverging.
    class PipelinePlan {
    public:
        int id = -1;
        QString name;
        QList<PlanStage> stages;

        // Rejected profiles are filed in the quarantine group by default.
        // Deleting them outright is opt-in, per plan: a test run that can
        // silently destroy data is not one anybody should have to trust.
        bool delete_rejected = false;

        // The plan a group left on "Default plan" runs. Exactly one plan carries
        // it - the repository enforces that. It used to mean "the lowest id",
        // which nothing in the interface said and nobody could change without
        // deleting and re-creating plans.
        bool is_default = false;

        // v2: when rejected profiles are filed.
        //   "end"       - after the last stage, as it always was. A cancelled run
        //                 leaves everything where it was.
        //   "stage"     - after each stage.
        //   "immediate" - as each verdict lands, inside the stage.
        // A string rather than an enum column so a plan written by a newer build
        // naming a fourth mode degrades to the safe one instead of being read as
        // some other number.
        QString reject_timing = RejectTiming::End;

        // v2: also ban each rejected server in the subscription that owns it, so
        // the next refresh strikes it out instead of bringing it back.
        // Independent of delete_rejected: quarantine plus a ban is the useful
        // combination - the profile stays for the record, the subscription stops
        // resupplying it.
        bool blacklist_rejected = false;

        PipelinePlan() = default;

        // The recipe PHANTOM ships: ping, then chain-ping the unreachable,
        // then a latency ceiling, then service checks. The last two are off
        // until asked for, but they arrive pre-filled - `serviceCheckIDs`
        // names the probes the stage runs - so that ticking the box is enough
        // to make it do something.
        [[nodiscard]] static PipelinePlan Default(const QList<int>& serviceCheckIDs = {});
    };
} // namespace Configs
