// Splitting "host:port" without breaking IPv6.
//
// Three parsers in the PC client did this by cutting on the first ':' —
// generate.cpp for the WARP endpoint and for a DNS address, wireguard.cpp for a
// wg-quick Endpoint. For "2001:4860:4860::8888" that yields host "2001" and port
// 4860, and for "[2606:4700:d0::a29f:c001]:2408" it yields host "[2606" and port
// 0 (V2-304, V2-305, V2-306). Neither is a crash: the profile simply never comes
// up, which is why it survived.
//
// Plain C++, no Qt, so the rules can be tested wherever a compiler exists — the
// same reason the chain picker and the LAN wire format live outside Qt.
//
// Bracketed form is the only unambiguous way to write v6+port, so that is what
// this accepts: [::1]:1080. A bare literal with several colons has no port by
// definition — "2001:4860:4860::8888" would lose its last group to a port read —
// and guessing there is worse than reporting "no port" and letting the caller
// apply its default.

#pragma once

#include <string>
#include <string_view>

namespace Global {

    struct HostPortSplit {
        std::string host;   // without brackets
        int port = -1;      // -1 when the input carries no port
        bool ok = false;
    };

    inline bool isSpace(const char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    }

    inline bool isPort(std::string_view s) {
        if (s.empty() || s.size() > 5) return false;
        int value = 0;
        for (const char c : s) {
            if (c < '0' || c > '9') return false;
            value = value * 10 + (c - '0');
        }
        return value >= 1 && value <= 65535;
    }

    inline HostPortSplit SplitHostPort(std::string_view raw) {
        HostPortSplit out;
        while (!raw.empty() && isSpace(raw.front())) raw.remove_prefix(1);
        while (!raw.empty() && isSpace(raw.back())) raw.remove_suffix(1);
        if (raw.empty()) return out;

        if (raw.front() == '[') {
            const auto close = raw.find(']');
            if (close == std::string_view::npos || close <= 1) return out;
            out.host.assign(raw.substr(1, close - 1));
            const auto rest = raw.substr(close + 1);
            if (!rest.empty()) {
                // Anything after the bracket has to be ":port"; "[::1]junk" is
                // not a host we can use, and silently dropping "junk" would hide
                // a config error.
                if (rest.front() != ':' || !isPort(rest.substr(1))) return out;
                int value = 0;
                for (const char c : rest.substr(1)) value = value * 10 + (c - '0');
                out.port = value;
            }
            out.ok = true;
            return out;
        }

        const auto first = raw.find(':');
        if (first == std::string_view::npos) {
            out.host.assign(raw);
            out.ok = true;
            return out;
        }
        if (raw.find(':', first + 1) != std::string_view::npos) {
            // Several colons and no brackets: a bare IPv6 literal, port unknown.
            out.host.assign(raw);
            out.ok = true;
            return out;
        }
        if (!isPort(raw.substr(first + 1))) return out;
        int value = 0;
        for (const char c : raw.substr(first + 1)) value = value * 10 + (c - '0');
        out.host.assign(raw.substr(0, first));
        out.port = value;
        out.ok = !out.host.empty();
        return out;
    }

}
