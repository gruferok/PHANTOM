#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>

#include <functional>
#include <memory>

class TestRunner;

namespace Configs {
    class Group;

    // Where each candidate ended up after one stage. A profile appears in
    // exactly one of the three lists, and every profile that leaves `keep`
    // carries a reason - an unexplained rejection is indistinguishable from a
    // bug, and the report exists to be read by a person deciding whether to
    // trust it.
    struct StageResult {
        QList<int> keep;     // survives into the next stage
        QList<int> reject;   // failed this stage; kept in its original group
        QList<int> relocate; // rescued through a newly built chain
        QHash<int, QString> reasons;

        // No fresh verdict for these inputs. They may remain in `keep`, but the
        // runner must leave their marker absent rather than writing a false pass.
        // Rescue stages use candidate ids here, just as in keep/relocate.
        QSet<int> undecided;

        // Why the stage decided nothing, when it decided nothing. A stage that
        // silently passes everything through looks identical in the report to
        // one that ran and approved everything, and the two call for opposite
        // reactions from whoever reads it.
        QString note;

        // Set when the stage found that its own measuring instrument is broken -
        // a service check whose credentials have expired answers "no verdict"
        // for every server, and letting that through approves the whole group.
        // The runner stops the run on it and files nothing more, exactly as the
        // clean-sweep guard does: a filter that cannot filter must say so rather
        // than pass everyone.
        QString abortRun;

        // Rescue stages only: candidate -> the chain profile built for it. The
        // runner feeds these chains through the stages that come after the
        // rescue, so a server saved by the reference is still held to the rest
        // of the plan - latency, speed and service checks - through the route it
        // will actually be used by.
        QHash<int, int> chainOf;

        void Reject(int profileID, const QString& reason) {
            reject.append(profileID);
            reasons.insert(profileID, reason);
        }

        void Relocate(int profileID, const QString& reason) {
            relocate.append(profileID);
            reasons.insert(profileID, reason);
        }
    };

    // Everything a stage may touch. Stages never reach for MainWindow: they get
    // the test runner and a logger, which is all any of them has needed so far.
    struct StageContext {
        std::shared_ptr<Group> group;
        int referenceProfileID = -1;
        // Where a rescue stage puts the chains it builds. Passed in rather than
        // read off `group`, because a run on an auxiliary group files into its
        // parent's chain group, and the stage has no business knowing that.
        int chainGroupID = -1;
        // Stage-specific settings straight out of the plan's stages_json.
        QJsonObject params;
        TestRunner* testRunner = nullptr;
        std::function<void(const QString&)> log;
        // Polled between units of work so a cancelled run stops promptly
        // instead of at the next stage boundary.
        std::function<bool()> stopRequested;
        // Polled between units of work to suspend execution without aborting.
        std::function<bool()> pauseRequested;
        // How far through its candidates a stage has got. Optional: a stage that
        // finishes in one step has nothing useful to say here, and a stage that
        // delegates to TestRunner is already drawn by TestRunner's own panel.
        // The stages that need it are the ones that make a network request per
        // profile and otherwise look, for minutes at a time, like nothing is
        // happening at all.
        std::function<void(int done, int total)> progress;

        // v2: pipeline v2, reject timing "immediate".
        //
        // Told as soon as a stage has decided against one profile, rather than
        // waiting for the StageResult. The runner batches these and files them
        // while the stage is still running, which is the whole point of the
        // "as soon as known" setting.
        //
        // Optional, and a stage that cannot answer per profile simply never calls
        // it - the final StageResult still lists everything, so the report and the
        // counters are the same either way. Called from whatever thread applied
        // the result, so the runner's end of it has to be thread-safe.
        std::function<void(int profileID, const QString& reason)> onRejected;

        // Called from probe threads when a profile settles on an explicit pass
        // or fail verdict within a stage, enabling durable mid-stage checkpoints.
        std::function<void(int profileID, bool passed, const QString& reason)> onItemVerdict;
    };

    // One filtering step. Kept deliberately small: a new stage is a new class,
    // and the runner never learns what any of them do.
    class Stage {
    public:
        virtual ~Stage() = default;

        // Stable key, matching the "type" field in stages_json.
        [[nodiscard]] virtual QString id() const = 0;

        // Shown in the progress panel and the report.
        [[nodiscard]] virtual QString displayName() const = 0;

        // A rescue stage is fed what earlier stages rejected instead of what
        // they kept. Chained retry is the reason this exists: it only has work
        // to do on servers a direct probe already gave up on, and modelling it
        // as a filter over survivors would mean it never saw them.
        //
        // The three result lists are read differently for a rescue stage:
        // `relocate` is what it saved, and `keep` is what stays rejected. It is
        // not a filter over survivors, so "keep" cannot mean "carry on".
        [[nodiscard]] virtual bool operatesOnRejected() const { return false; }

        [[nodiscard]] virtual StageResult run(const StageContext& ctx, const QList<int>& candidates) = 0;
    };

    // Builds the stage for a plan entry, or null when the type is unknown -
    // a plan written by a newer PHANTOM must not abort an older one's run.
    std::unique_ptr<Stage> MakeStage(const QString& type);
} // namespace Configs
