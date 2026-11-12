// v2: V2-309 — a brace inside a JSON string is text, not structure.
//
// The subscription splitter walks the text counting braces to find where an object
// ends. That is correct only while the braces it sees are structural: `{"name":"a}b"}`
// has three closing braces' worth of characters and one closing brace of structure, and
// the old counter stopped at the one inside the value. The piece then went to the JSON
// parser truncated and the server vanished from the subscription — silently, because a
// dropped server is not an error anyone reports.
//
// Plain C++ (the HostPort.h precedent): the rule is the same for char and QChar, so the
// test instantiates it with both. The char16_t case is not decoration — it is the shape
// QString has, and instantiating it here is what would catch a scan that only compiles
// for narrow characters.

#include "include/configs/sub/JsonScan.h"

#include <cstdio>
#include <string>

namespace {
    int failures = 0;

    void fail(const char *what, const std::string &detail) {
        std::fprintf(stderr, "JsonScanTest: %s — %s\n", what, detail.c_str());
        ++failures;
    }

    template <typename Char>
    std::size_t objectEnd(const std::basic_string<Char> &s, std::size_t begin) {
        return Subscription::JsonScan::ObjectEnd(s.data(), s.size(), begin);
    }

    template <typename Char>
    std::vector<std::string> split(const std::basic_string<Char> &s) {
        std::vector<std::string> out;
        for (const auto &r : Subscription::JsonScan::SplitTopLevel(s.data(), s.size())) {
            std::string piece;
            for (std::size_t i = r.begin; i < r.end; ++i) piece.push_back(static_cast<char>(s[i]));
            out.push_back(piece);
        }
        return out;
    }

    template <typename Char>
    void expectPiece(const std::basic_string<Char> &text, const std::string &want, int line) {
        const auto pieces = split(text);
        const std::string got = pieces.empty() ? std::string("<nothing>") : pieces.front();
        if (got != want) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "line %d: want '%s', got '%s' (%zu pieces)",
                          line, want.c_str(), got.c_str(), pieces.size());
            fail("split", buf);
        }
    }

    template <typename Char>
    void expectEnd(const std::basic_string<Char> &text, std::size_t want, int line) {
        const auto got = objectEnd(text, 0);
        if (got != want) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "line %d: want end %zu, got %zu", line, want, got);
            fail("object end", buf);
        }
    }

    template <typename Char>
    void run(const char *what) {
        const std::basic_string<Char> closeInside = {'{', '"', 'n', 'a', 'm', 'e', '"', ':',
                                                     '"', 'a', '}', 'b', '"', '}'};
        // The card: `{"name":"a}b"}` — the object ends at its last brace.
        expectEnd(closeInside, closeInside.size() - 1, __LINE__);
        expectPiece(closeInside, "{\"name\":\"a}b\"}", __LINE__);

        // An opening brace inside a string must not raise the depth, or the object
        // swallows whatever follows it.
        const std::basic_string<Char> openInside = {'{', '"', 'a', '"', ':', '"', '{', '{', '"', '}'};
        expectEnd(openInside, openInside.size() - 1, __LINE__);

        // An escaped quote does not end the string.
        const std::basic_string<Char> escaped = {'{', '"', 'a', '"', ':', '"', 'x', '\\', '"',
                                                 '}', 'y', '"', '}'};
        expectEnd(escaped, escaped.size() - 1, __LINE__);

        // A single backslash escapes the quote that follows it, so the string runs on
        // and the brace inside it is text: `{"a":"\"}"` ends at its last brace.
        const std::basic_string<Char> trailingBackslash = {'{', '"', 'a', '"', ':', '"', '\\',
                                                           '"', '}', '"', '}'};
        expectEnd(trailingBackslash, trailingBackslash.size() - 1, __LINE__);

        // Two backslashes are one escaped backslash, and the quote after them closes the
        // string — an escape is not a blanket "ignore the next brace". The object ends at
        // the brace right after the value, and the trailing bytes are the caller's problem.
        const std::basic_string<Char> doubledBackslash = {'{', '"', 'a', '"', ':', '"', '\\', '\\',
                                                          '"', '}'};
        expectEnd(doubledBackslash, doubledBackslash.size() - 1, __LINE__);

        // Nested objects, with a brace inside a nested string.
        const std::basic_string<Char> nested = {'{', '"', 'a', '"', ':', '{', '"', 'b', '"', ':',
                                                '"', '}', '"', '}', '}'};
        expectEnd(nested, nested.size() - 1, __LINE__);

        // Nothing to close: the caller gets npos and keeps what it already has.
        const std::basic_string<Char> unbalanced = {'{', '"', 'a', '"', ':', '1'};
        if (objectEnd(unbalanced, 0) != Subscription::JsonScan::npos)
            fail("unbalanced", std::string(what) + ": an unterminated object must report npos");

        // Empty object.
        const std::basic_string<Char> empty = {'{', '}'};
        expectEnd(empty, 1, __LINE__);

        // Two objects on two lines, one of them holding a brace in a value.
        const std::basic_string<Char> two = {'{', '"', 'a', '"', ':', '"', '}', '"', '}', '\n',
                                             '{', '"', 'b', '"', ':', '1', '}'};
        const auto pieces = split(two);
        if (pieces.size() != 2 || pieces[0] != "{\"a\":\"}\"}" || pieces[1] != "{\"b\":1}")
            fail("two objects", std::string(what) + ": got " + std::to_string(pieces.size()) +
                                    " piece(s), first '" + (pieces.empty() ? "" : pieces[0]) + "'");

        // A bare link line next to an object, object spanning lines, trailing newline.
        const std::basic_string<Char> mixed = {'v', 'm', 'e', 's', 's', ':', '/', '/', 'x', '\n',
                                               '{', '\n', '"', 'a', '"', ':', '1', '\n', '}', '\n'};
        const auto mixedPieces = split(mixed);
        if (mixedPieces.size() != 2 || mixedPieces[0] != "vmess://x" || mixedPieces[1] != "{\n\"a\":1\n}")
            fail("mixed", std::string(what) + ": got " + std::to_string(mixedPieces.size()) + " piece(s)");

        // Blank lines are skipped, not emitted as empty pieces.
        const std::basic_string<Char> blanks = {'\n', '\n', 'a', '\n', '\n', 'b', '\n'};
        const auto blankPieces = split(blanks);
        if (blankPieces.size() != 2 || blankPieces[0] != "a" || blankPieces[1] != "b")
            fail("blank lines", std::string(what) + ": got " + std::to_string(blankPieces.size()) + " piece(s)");

        // An unterminated object stops the walk but keeps the pieces before it.
        const std::basic_string<Char> cut = {'a', '\n', '{', '"', 'x', '"', ':', '1'};
        const auto cutPieces = split(cut);
        if (cutPieces.size() != 1 || cutPieces[0] != "a")
            fail("truncated", std::string(what) + ": the lines before a broken object must survive");

        std::printf("  ok   %s\n", what);
    }
}

int main() {
    run<char>("char");
    run<char16_t>("char16_t (the shape QString has)");

    if (failures == 0) {
        std::puts("JsonScanTest: ok");
        return 0;
    }
    std::fprintf(stderr, "JsonScanTest: %d failure(s)\n", failures);
    return 1;
}
