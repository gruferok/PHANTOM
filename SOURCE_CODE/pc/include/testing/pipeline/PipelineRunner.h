#pragma once

#include "include/testing/pipeline/Stage.h"

#include <QHash>
#include <QMutex>
#include <QSet>
#include <QList>
#include <QString>

#include <functional>
#include <memory>

class TestRunner;

namespace Configs {
    class Group;
    class PipelinePlan;

    // What one run did, in enough detail to be argued with. Every profile that
    // left the survivors carries the stage and the reason, because a filter
    // whose decisions cannot be inspected is a filter nobody should enable on a
    // subscription they depend on.
    struct PipelineReport {
        struct StageReport {
            QString stageID;
            QString displayName;
            int received = 0;
            int kept = 0;
            int rejected = 0;
            int relocated = 0;
            // Set when the stage judged nothing and there is a reason worth
            // showing - it was skipped, or it ran but had nothing to decide on.
            QString note;
            // A stage that never ran at all, as opposed to one that ran and
            // kept everybody. The report draws them differently.
            bool skipped = false;
        };

        QList<StageReport> stages;
        QList<int> survivors;
        QList<int> rejected;
        QList<int> relocated;
        QHash<int, QString> reasons;

        // v2: where each rejected profile ended up - "quarantine", "deleted",
        // and either of those with "blacklisted" beside it. With the filing no
        // longer happening in one place at the end, "rejected" on its own stopped
        // answering the question the reader actually has.
        QHash<int, QString> destinations;

        // v2: how many had already been filed when the run was cancelled or cut
        // short. Filing as the run goes cannot be undone, so a report that says
        // "nothing was moved" would be a lie whenever this is not zero.
        int alreadyFiled = 0;

        bool aborted = false;
        QString abortReason;
        // v2: set when `aborted` came from the clean-sweep guard rather than from
        // a cancel. The two read differently: one is the run refusing to trust its
        // own result, the other is the user pressing Stop.
        bool stoppedByGuard = false;

        // Where the run started, so the report can offer to undo itself.
        int sourceGroupID = -1;
        int quarantineGroupID = -1;
        int chainGroupID = -1;
        int aliveGroupID = -1;

        // How many the run actually started with. Read from the first stage that
        // ran rather than the first listed: a skipped stage reports nothing
        // received, and taking that as the size of the run would disarm the
        // clean-sweep guard that depends on it.
        [[nodiscard]] int totalReceived() const {
            for (const auto& stage : stages) {
                if (!stage.skipped) return stage.received;
            }
            return 0;
        }
    };

    // What the UI needs to draw a run while it happens. Every field is optional:
    // a caller that only wants the report leaves them empty.
    //
    // Separate from the log callback because a log line scrolls away, and the
    // question being asked of a long run is not "what happened" but "is it still
    // moving". Only the ping stages answered that before, and only because
    // TestRunner draws its own panel; the service checks, which are the slowest
    // part by far, looked identical to a hung program.
    struct PipelineProgress {
        // A stage is beginning. `total` is how many profiles it was handed.
        std::function<void(int stageIndex, int stageCount, const QString& stageName, int total)> stageStarted;
        // Progress within the current stage.
        std::function<void(int done, int total)> advanced;
        // A durable batch of per-profile stage markers was committed. The UI
        // uses this to redraw and re-apply the selected marker sort.
        std::function<void()> markersChanged;
        // The run is over, however it ended.
        std::function<void()> finished;
    };

    // Drives a plan's stages over one subscription. Knows about ordering,
    // cancellation and where survivors and casualties are filed; knows nothing
    // about what any individual stage measures.
    class PipelineRunner {
    public:
        explicit PipelineRunner(TestRunner* testRunner) : testRunner_(testRunner) {}

        PipelineRunner(const PipelineRunner&) = delete;
        PipelineRunner& operator=(const PipelineRunner&) = delete;

        // Blocking; call from a worker thread. `log`, `stopRequested`, and `pauseRequested` may be
        // empty. `candidateIDs`, if non-empty, restricts the run to specific profiles instead of
        // group->Profiles().
        PipelineReport Run(const std::shared_ptr<Group>& group,
                           const std::shared_ptr<PipelinePlan>& plan,
                           const std::function<void(const QString&)>& log = {},
                           const std::function<bool()>& stopRequested = {},
                           const PipelineProgress& progress = {},
                           const std::function<bool()>& pauseRequested = {},
                           const QList<int>& candidateIDs = {});

    private:
        // Confirms the reference server answers before anything is judged
        // against it. Returns false with a reason when it does not.
        bool referenceIsAlive(const std::shared_ptr<Group>& group, QString& reason);

        // Finds or creates the auxiliary group, saving the id back onto the
        // subscription so the next run reuses it.
        int ensureGroup(const std::shared_ptr<Group>& group, int Group::*field, const QString& suffix);

        // Whose auxiliary groups this run files into. Normally the group being
        // run; for a run on a group that is itself an auxiliary of another - the
        // scheduled re-check of the survivors, most of all - the parent's, so
        // that rechecking "pool · alive" demotes into "pool · quarantine"
        // instead of growing "pool · alive · quarantine" beside it.
        std::shared_ptr<Group> filingOwner(const std::shared_ptr<Group>& group) const;

        // v2: the act of filing rejected profiles, pulled out of fileResults so
        // that all three reject timings share one implementation.
        //
        // It remembers what it has already done. That is what makes "file as the
        // run goes" safe to combine with the final pass: a profile quarantined
        // during a stage must not be moved again - by then it is not even in the
        // group the move would come from - and must not be counted twice.
        class RejectFiler {
        public:
            RejectFiler(PipelineRunner& runner, const std::shared_ptr<Group>& group,
                        const std::shared_ptr<Group>& owner, const std::shared_ptr<PipelinePlan>& plan,
                        PipelineReport& report, const std::function<void(const QString&)>& log)
                : runner_(runner), group_(group), owner_(owner), plan_(plan), report_(report), log_(log) {}

            // Files everything in `profileIDs` that has not been filed yet.
            // Returns how many were filed by this call.
            int File(const QList<int>& profileIDs, const QHash<int, QString>& reasons);

            [[nodiscard]] int FiledCount() const;
            [[nodiscard]] QList<int> Filed() const;

        private:
            PipelineRunner& runner_;
            std::shared_ptr<Group> group_;
            std::shared_ptr<Group> owner_;
            std::shared_ptr<PipelinePlan> plan_;
            PipelineReport& report_;
            std::function<void(const QString&)> log_;

            // Called from the runner thread at stage boundaries and from the
            // immediate filer's own thread; never at the same time, because the
            // runner stops that thread before it touches anything itself. The
            // mutex is there so that invariant does not have to be re-proved
            // every time someone edits the loop.
            mutable QMutex mu_;
            QList<int> filedOrder_;
            QSet<int> filed_;
            // One line per run, not per batch: the pool has sources rather than a
            // subscription, so the blacklist cannot apply to it.
            bool saidPoolHasNoSubscription_ = false;
        };

        void fileResults(const std::shared_ptr<Group>& group,
                         const std::shared_ptr<Group>& owner,
                         const std::shared_ptr<PipelinePlan>& plan,
                         PipelineReport& report,
                         RejectFiler& filer,
                         const std::function<void(const QString&)>& log);

        TestRunner* testRunner_;
    };
} // namespace Configs
