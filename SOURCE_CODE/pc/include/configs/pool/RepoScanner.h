#pragma once

#include <QString>
#include <QStringList>
#include <functional>

namespace Configs {
    struct RepoScan {
        // Raw file URLs, in the order the repository lists them.
        QStringList urls;
        // Set when nothing could be discovered at all. `urls` is then empty and
        // the caller must treat the source as unread, not as empty.
        QString error;
        // Discovered, but with a caveat the user should see - a tree too large
        // to return whole, or a file cap that cut the list short.
        QString warning;
        int blobs = 0;     // files in the tree, before filtering
        int skipped = 0;   // files filtered out as obviously not servers
    };

    // Turns a link to a repository into the list of files inside it that could
    // hold servers, so that a project publishing its servers across dozens of
    // files is one source instead of dozens.
    //
    // The filter is a denylist, not an allowlist: subscription files are named
    // anything at all - "Splitted-By-Protocol/vless.txt", "sub/1", "All_Configs_Sub.txt" -
    // and plenty carry no extension, so an allowlist would miss more than it caught.
    // Whether a file really holds servers is decided by parsing it, not by its
    // name; this pass only avoids downloading the obviously pointless.
    class RepoScanner {
    public:
        // True for links this scanner understands. Everything else stays a
        // plain address, which is the honest outcome: silently scanning nothing
        // would look exactly like a repository with no servers in it.
        [[nodiscard]] static bool Handles(const QString& url);

        // Performs network requests and blocks; call it off the UI thread.
        static RepoScan Discover(const QString& url, const std::function<void(const QString&)>& log);
    };
} // namespace Configs
