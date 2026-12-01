#pragma once

#include <QString>
#include <QStringList>

namespace Configs {
    // Where the pool's servers come from. A source is either one or more
    // subscription URLs that are re-fetched on every refresh, or a block of
    // share links typed in once and kept as-is.
    //
    // The distinction is not cosmetic: a subscription owns its servers, so one
    // that stops listing a server means the server is gone, while a typed block
    // is only ever changed by the user.
    //
    // UrlList is a Subscription that holds several addresses under one name.
    // It exists because subscriptions travel in packs - a repository publishes
    // its servers across dozens of files - and a list of forty of them is forty
    // rows to name, enable and read the status of, for one logical source.
    //
    // Repository is the same thing with the list discovered instead of typed:
    // the payload names a project, and every refresh asks it which files it has
    // now. That is the difference that earns it a kind of its own - a list
    // typed today goes stale when the project adds a file tomorrow.
    enum class SourceKind {
        Subscription,
        Raw,
        UrlList,
        Repository,
    };

    QString SourceKindToString(SourceKind kind);
    SourceKind SourceKindFromString(const QString& raw);
    class PoolSource;
    [[nodiscard]] QString FormatSourceUrlLabel(const QString& url);
    [[nodiscard]] QString FormatDefaultSourceName(const PoolSource& source);

    class PoolSource {
    public:
        int id = -1;
        QString name;
        SourceKind kind = SourceKind::Subscription;

        // The URL for a subscription or a repository, one URL per line for a
        // list, the share links themselves for a raw source. One field rather
        // than four because exactly one is ever set, and further columns would
        // only invite them to disagree.
        QString payload;

        // The addresses this source fetches, in order and without repeats, as
        // far as they can be known without touching the network. Empty for a
        // raw source, whose payload is the content itself, and for a repository,
        // whose addresses only exist once it has been scanned.
        [[nodiscard]] QStringList Urls() const;

        // A disabled source is left alone entirely: not fetched, and its
        // servers are neither refreshed nor removed. That is what makes it
        // different from deleting the source, which takes its servers with it.
        bool enabled = true;

        // Which client identity the fetch presents. -1 inherits the global
        // settings, same as a subscription group.
        int identity_id = -1;

        // Outcome of the last refresh: when it ran, how many links it yielded,
        // and why it failed if it did. Kept so a source that quietly stopped
        // working is visible without reading the log.
        qint64 last_updated = 0;
        int last_count = 0;
        QString last_error;

        // What the source is currently worth, recomputed after a refresh and
        // after a plan run.
        //
        // `listed` is every server this source names, including ones another
        // source names too - that is the denominator the source is judged
        // against. `alive` is how many of them passed the plan. `unique_alive`
        // is how many of those live servers no other source lists, which is the
        // only one of the three that answers "what do I lose if I delete this
        // subscription": a source whose every server is also carried by another
        // can go without costing anything, however good its numbers look.
        int listed_count = 0;
        int alive_count = 0;
        int unique_alive_count = 0;
        qint64 stats_at = 0;

        PoolSource() = default;
    };
} // namespace Configs
