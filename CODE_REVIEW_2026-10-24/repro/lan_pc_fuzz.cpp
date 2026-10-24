// PHANTOM code review 2026-10-24 — grade-A check of the REAL PC LAN-sync parser
// (SOURCE_CODE/pc/src/sync/LanSyncProtocol.cpp) against hostile Content-Length values.
//
// Purpose: compare with the phone, where parseResponse accepts "-5" (BUG-S03).
// The PC contentLength() accepts digits only, so every case below must come back
// as a clean error without crashing/hanging.
//
// Build & run (from repo root, one line):
//   g++ -std=c++20 -Wall -Wextra -ISOURCE_CODE/pc CODE_REVIEW_2026-10-24/repro/lan_pc_fuzz.cpp SOURCE_CODE/pc/src/sync/LanSyncProtocol.cpp -o /tmp/lan_pc_fuzz && /tmp/lan_pc_fuzz
#include "include/sync/LanSyncProtocol.h"

#include <cstdio>
#include <string>

using namespace LanSync;

static void tryResponse(const char *label, const std::string &raw) {
    const auto r = ParseResponse(raw);
    std::printf("[response] %-28s ok=%d status=%d bodySize=%zu error='%s'\n",
                label, r.ok ? 1 : 0, static_cast<int>(r.status), r.body.size(), r.error.c_str());
}

static void tryRequest(const char *label, const std::string &raw) {
    const auto r = ParseRequest(raw);
    std::printf("[request ] %-28s ok=%d complete=%d bodySize=%zu error='%s'\n",
                label, r.ok ? 1 : 0, r.complete ? 1 : 0, r.body.size(), r.error.c_str());
}

int main() {
    const std::string lens[] = {"-5", "+5", " 5", "5 ", "5x", "0", "0005",
                                "99999999999999999999999999", "16777217", "4294967295"};
    for (const auto &len : lens) {
        tryResponse(len.c_str(),
                    "HTTP/1.1 200 OK\r\nContent-Length: " + len + "\r\n\r\nhello");
        tryRequest(len.c_str(),
                   "POST /v1/bundle HTTP/1.1\r\nContent-Length: " + len + "\r\n\r\nhello");
    }
    // Duplicate headers: which one wins on PC vs phone (Kotlin headerValue: first)?
    tryResponse("dup 5 then -5",
                "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nContent-Length: -5\r\n\r\nhello");
    tryResponse("dup -5 then 5",
                "HTTP/1.1 200 OK\r\nContent-Length: -5\r\nContent-Length: 5\r\n\r\nhello");
    std::printf("done — no crash, no hang\n");
    return 0;
}
