#pragma once

#include <cstddef>
#include <utility>
#include <vector>

namespace Subscription {
    namespace JsonScan {

        inline constexpr std::size_t npos = std::size_t(-1);

        // End index (inclusive) of the JSON object that starts at `begin`, or npos if it
        // never closes.
        //
        // Braces inside strings are not structure (V2-309). A plain counter over '{' and
        // '}' ends `{"name":"a}b"}` at the brace inside the value, so the piece handed to
        // the JSON parser is truncated and the server is silently dropped from the
        // subscription — or, when the string holds an opening brace, the counter never
        // comes back down and one object swallows the ones after it. Escapes matter for
        // the same reason: in `"say \"hi\""` the closing quote is escaped and does not end
        // the string.
        //
        // Templated over the character type rather than taking QString: the rule is the
        // same for char and for QChar, and keeping it Qt-free is what lets a test run it
        // (the HostPort.h precedent). Same units in, same units out — an index into a
        // QString is in QChars, not bytes, so converting to UTF-8 and back would trade
        // this bug for an off-by-N on any non-ASCII subscription.
        template <typename Char>
        std::size_t ObjectEnd(const Char *s, const std::size_t n, const std::size_t begin) {
            int depth = 0;
            bool inString = false;
            bool escaped = false;

            for (std::size_t i = begin; i < n; ++i) {
                const Char c = s[i];
                if (inString) {
                    if (escaped) escaped = false;
                    else if (c == '\\') escaped = true;
                    else if (c == '"') inString = false;
                    continue;
                }
                if (c == '"') {
                    inString = true;
                    continue;
                }
                if (c == '{') {
                    ++depth;
                    continue;
                }
                if (c == '}') {
                    if (--depth == 0) return i;
                }
            }
            return npos;
        }

        struct Range {
            std::size_t begin = 0; // inclusive
            std::size_t end = 0;   // exclusive
            std::size_t size() const { return end - begin; }
        };

        // Splits subscription text into its top-level pieces: an object is one piece no
        // matter how many lines it spans, and anything else is one piece per line.
        // An object that never closes ends the walk with whatever was collected so far,
        // which is what the caller did before — a truncated subscription must not take
        // the lines it did manage to parse down with it.
        template <typename Char>
        std::vector<Range> SplitTopLevel(const Char *s, const std::size_t n) {
            std::vector<Range> out;
            std::size_t i = 0;

            while (i < n) {
                if (s[i] == '\n') {
                    ++i;
                    continue;
                }
                if (s[i] == '{') {
                    const std::size_t end = ObjectEnd(s, n, i);
                    if (end == npos) return out;
                    out.push_back({i, end + 1});
                    i = end + 1;
                    continue;
                }
                std::size_t lineEnd = i;
                while (lineEnd < n && s[lineEnd] != '\n') ++lineEnd;
                out.push_back({i, lineEnd});
                i = lineEnd + 1; // past the newline
            }
            return out;
        }

    } // namespace JsonScan
} // namespace Subscription
