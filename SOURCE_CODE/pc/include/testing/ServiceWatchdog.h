#pragma once

#include <QString>

#include <functional>

namespace Configs {
    // Watches the server currently carrying traffic with a service check, and
    // steers the auto-selector off it when the service refuses.
    //
    // Why this exists next to the selector rather than inside it: the selector
    // already re-probes the member in use every few seconds, but its probe is a
    // URL test, and a URL test can only answer "does this server answer". A
    // server that answers perfectly while the service it was chosen for turns
    // its region away is, to that probe, in excellent health. The verdict
    // wanted here comes from a check's rules over the response body - which is
    // what PHANTOM's service checks already express.
    //
    // Doing it here also keeps sing-box out of it. The selector's logic lives in
    // a fork of sing-box that is a dependency, not part of this tree; teaching
    // its prober about service checks would mean maintaining a second fork.
    class ServiceWatchdog {
    public:
        // One round: read who is carrying traffic, check them, act if refused.
        // Blocking - it makes a request over the tunnel - so call it off the UI
        // thread. Returns immediately when there is nothing to watch.
        static void Tick(const std::function<void(const QString&)>& log);

        // Forgets which members were found blocked. They are named by tag, and a
        // tag only means anything within one built config.
        static void Reset();
    };
} // namespace Configs
