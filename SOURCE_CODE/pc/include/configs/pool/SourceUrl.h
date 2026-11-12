#pragma once

#include <QString>

namespace Configs {
    // Turns the link a person actually has into the link that returns the file.
    //
    // Forge web addresses are not download addresses. Pasting what the browser
    // shows gets an HTML page: measured on 2026-08-17 against a real source
    // list, gitverse.ru/<o>/<r>/content/<branch>/<file> answers 200 with 898 KB
    // of markup, and the same file behind the API address answers 73 KB of
    // vless:// links. The parser finds no servers in the markup and the source
    // simply reads as empty - there is no error anywhere, which is what makes
    // this worth normalising rather than documenting.
    class SourceUrl {
    public:
        // The address that serves the file itself, or empty when the input is
        // already one, or is a host this knows nothing about. Only shapes
        // verified against the live host are rewritten: a wrong guess would
        // turn a working address into a broken one, which is worse than leaving
        // it alone.
        //
        // `wasPage` separates the two reasons a rewrite happens, because only
        // one of them is worth telling the user about: an address that served
        // markup was silently bringing back nothing and they should fix it,
        // while `github.com/…/raw/…` already worked and is rewritten only to
        // skip a redirect and to let Mirror() recognise the result.
        [[nodiscard]] static QString RawFile(const QString& url, bool* wasPage = nullptr);

        // A CDN copy of a raw GitHub file address, or empty when it is not one.
        //
        // GitHub rate-limits raw.githubusercontent per IP, and a source holding
        // dozens of addresses walks into that on its first refresh - measured
        // 2026-08-17, every raw request answered 429 while the API itself still
        // worked. jsDelivr serves the same bytes without that limit. Its copy of
        // a branch can lag by hours, which is why this is a fallback and not the
        // first choice: stale servers beat no servers, fresh ones beat both.
        [[nodiscard]] static QString Mirror(const QString& url);
    };
} // namespace Configs
