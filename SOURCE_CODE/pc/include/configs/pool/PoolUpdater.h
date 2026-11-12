#pragma once

#include <QList>
#include <QString>
#include <functional>

namespace Configs {
    // What one source contributed to a refresh.
    struct PoolSourceOutcome {
        int sourceID = -1;
        QString name;
        // True only when every address the source lists was read. A source that
        // half-answered is not authoritative about what it no longer lists -
        // see the note on retirement in PoolUpdater::Run.
        bool ok = false;
        int parsed = 0;    // links it yielded, after collapsing repeats within itself
        int urlsOk = 0;    // addresses that answered
        int urlsTotal = 0; // addresses it lists; 0 for a source of pasted links
        QString error;     // first failure, or the only one
    };

    struct PoolReport {
        QList<PoolSourceOutcome> sources;
        int added = 0;      // servers new to the pool
        int kept = 0;       // already pooled, left alone with their test results
        int released = 0;   // let out of quarantine because the sentence expired
        int held = 0;       // listed again, but still serving quarantine
        int removed = 0;    // dropped because the owning source stopped listing them
        int poolGroupID = -1;
        bool aborted = false;
        QString abortReason;
    };

    // Merges every enabled source into one pool group, collapsing duplicates
    // across sources and honouring the quarantine.
    //
    // Runs in two phases on purpose. Everything is fetched and parsed first,
    // and only then is the pool reconciled - so a source that failed to
    // download cannot be read as "this source now lists nothing" and take its
    // servers down with it.
    class PoolUpdater {
    public:
        // Call off the UI thread: it performs network requests and blocks.
        static PoolReport Run(const std::function<void(const QString&)>& log = {},
                              const std::function<bool()>& stopRequested = {},
                              const std::function<bool()>& pauseRequested = {});

        // Recomputes what each source is currently worth: how many of the
        // servers it lists are alive, and how many of those no other source
        // lists. Reads the listing table written by the last refresh, so it is
        // cheap and can be called whenever the answer may have changed - after a
        // refresh, and after a plan run, which is what decides "alive".
        //
        // Separate from Run because the two questions are separate: a refresh
        // changes which servers exist, a run changes which of them work, and the
        // figures would be a cycle out of date if only the first recomputed them.
        static void RefreshSourceStats();
    };
} // namespace Configs
