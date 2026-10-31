// v2: the host/port split must not eat IPv6 addresses.
//
// V2-304: a DNS address "2001:4860:4860::8888" used to become host "2001",
//         port 4860 — the profile simply never came up.
// V2-305: a WARP endpoint "[2606:4700:d0::a29f:c001]:2408" became host "[2606",
//         port 0.
// V2-306: a wg-quick Endpoint in the same bracketed form produced a garbage
//         profile without an error.
//
// A plain executable rather than a Qt Test one: the rule is plain C++, and this
// way it builds and runs wherever a compiler does.

#include "include/global/HostPort.h"

#include <cstdio>
#include <string_view>

namespace {
    int failures = 0;

    void check(const bool condition, const char *expression, const int line) {
        if (condition) return;
        std::fprintf(stderr, "HostPortTest.cpp:%d: %s\n", line, expression);
        ++failures;
    }

    void expect(std::string_view input, std::string_view host, int port, int line) {
        const auto got = Global::SplitHostPort(input);
        check(got.ok, "ok", line);
        check(got.host == host, "host", line);
        check(got.port == port, "port", line);
        if (!got.ok || got.host != host || got.port != port) {
            std::fprintf(stderr, "  input '%s' -> ok=%d host='%s' port=%d, want host='%s' port=%d\n",
                         std::string(input).c_str(), int(got.ok), got.host.c_str(), got.port,
                         std::string(host).c_str(), port);
        }
    }

    void expectRejected(std::string_view input, int line) {
        const auto got = Global::SplitHostPort(input);
        if (got.ok) {
            std::fprintf(stderr, "HostPortTest.cpp:%d: '%s' was accepted, want rejected\n",
                         line, std::string(input).c_str());
            ++failures;
        }
    }

    // The three shapes the client actually meets.
    void ipv4AndHostnames() {
        expect("8.8.8.8:53", "8.8.8.8", 53, __LINE__);
        expect("8.8.8.8", "8.8.8.8", -1, __LINE__);
        expect("dns.google", "dns.google", -1, __LINE__);
        expect("dns.google:853", "dns.google", 853, __LINE__);
        expect("  1.1.1.1:53  ", "1.1.1.1", 53, __LINE__);
    }

    // V2-304: a bare IPv6 resolver has no port, and the last group is not one.
    void bareIpv6KeepsEveryGroup() {
        expect("2001:4860:4860::8888", "2001:4860:4860::8888", -1, __LINE__);
        expect("2606:4700:4700::1111", "2606:4700:4700::1111", -1, __LINE__);
        expect("::1", "::1", -1, __LINE__);
        expect("fe80::1", "fe80::1", -1, __LINE__);
    }

    // V2-305 / V2-306: the bracketed form is the only unambiguous v6+port.
    void bracketedIpv6CarriesAPort() {
        expect("[2606:4700:d0::a29f:c001]:2408", "2606:4700:d0::a29f:c001", 2408, __LINE__);
        expect("[::1]:1080", "::1", 1080, __LINE__);
        expect("[2001:db8::1]:65535", "2001:db8::1", 65535, __LINE__);
        expect("[2001:db8::1]", "2001:db8::1", -1, __LINE__);
    }

    void rejectsWhatItCannotUse() {
        expectRejected("", __LINE__);
        expectRejected("   ", __LINE__);
        expectRejected("[::1]:0", __LINE__);       // port 0 is not a remote port
        expectRejected("[::1]:70000", __LINE__);   // out of range
        expectRejected("[::1]:junk", __LINE__);
        expectRejected("[::1]junk", __LINE__);     // silently dropping junk hides a config error
        expectRejected("[::1", __LINE__);          // no closing bracket
        expectRejected("host:junk", __LINE__);     // one colon, but not a port
    }
}

int main() {
    ipv4AndHostnames();
    bareIpv6KeepsEveryGroup();
    bracketedIpv6CarriesAPort();
    rejectsWhatItCannotUse();

    if (failures == 0) {
        std::puts("HostPortTest: ok");
        return 0;
    }
    std::fprintf(stderr, "HostPortTest: %d failure(s)\n", failures);
    return 1;
}
