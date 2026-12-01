#pragma once

#include <QHash>
#include <QList>
#include <QString>

#include <functional>

namespace Configs {
    class ServiceCheck;

    // Runs one service check across a set of profiles and reports a verdict for
    // each. Lives here rather than as another method on TestRunner so PHANTOM's
    // code stays in PHANTOM's files: upstream Throne moves quickly, and every
    // edit grafted into one of its sources is paid for again at the next merge.
    class ServiceTestDriver {
    public:
        struct Outcome {
            QString verdict; // one of Configs::Verdict
            QString matchedRule;
            int status = 0;
            qint64 latencyMs = 0;
            QString error;
        };

        // Blocking; call from a worker thread. Every profile comes back with a
        // verdict rather than missing, so a caller never has to guess what
        // silence meant. The distinction that matters: Verdict::Unreachable is
        // the service refusing to answer through that server, while
        // Verdict::Unknown is this side failing to ask - a config that would not
        // build, a core that did not reply, a cancelled run. Only the first is
        // evidence against the server.
        static QHash<int, Outcome> Run(const QList<int>& profileIDs,
                                       const ServiceCheck& check,
                                       int concurrency,
                                       const std::function<bool()>& stopRequested = {},
                                       // Called after each batch with how many profiles have been
                                       // answered for so far. A sweep of thousands otherwise shows
                                       // nothing at all until it finishes.
                                       const std::function<void(int done, int total)>& onProgress = {},
                                       // v2: called once per profile as its verdict is reached, so a
                                       // caller can act on it while the sweep is still running - the
                                       // "as soon as known" reject timing is what this exists for.
                                       // Fires on the thread that ran the batch; every profile that
                                       // appears in the returned hash appears here exactly once.
                                       const std::function<void(int profileID, const Outcome& outcome)>&
                                           onResult = {},
                                       const std::function<bool()>& pauseRequested = {});
    };
} // namespace Configs
