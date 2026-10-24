// PHANTOM LAN sync, v1 — framing and authorization.
//
// A plain executable rather than a Qt Test one: the wire format is plain C++, so
// this builds and runs wherever a compiler does. That matters more here than
// anywhere else in the tree — two different applications (Qt and Kotlin) speak
// this protocol, and the tests are the only place the two implementations can be
// held to one definition.

#include "include/sync/LanSyncProtocol.h"

#include <cstdio>
#include <string>

using namespace LanSync;

namespace {
    int failures = 0;

    void check(const bool condition, const char *expression, const int line) {
        if (condition) return;
        std::fprintf(stderr, "LanSyncProtocolTest.cpp:%d: %s\n", line, expression);
        ++failures;
    }

    void checkEqual(const std::string &actual, const std::string &expected, const char *expression,
                    const int line) {
        if (actual == expected) return;
        std::fprintf(stderr, "LanSyncProtocolTest.cpp:%d: %s -> \"%s\" (expected \"%s\")\n", line,
                     expression, actual.c_str(), expected.c_str());
        ++failures;
    }

    void aBuiltRequestComesBackWhole() {
        const auto raw = BuildRequest("POST", "/v1/bundle", "123456", R"({"version":1})");
        const auto request = ParseRequest(raw);
        check(request.ok, "a complete request parses", __LINE__);
        check(request.complete, "a complete request is complete", __LINE__);
        checkEqual(request.method, "POST", "method", __LINE__);
        checkEqual(request.path, "/v1/bundle", "path", __LINE__);
        checkEqual(request.code, "123456", "code", __LINE__);
        checkEqual(request.body, R"({"version":1})", "body", __LINE__);
    }

    void aGetCarriesNoBodyAndNoContentLength() {
        const auto raw = BuildRequest("GET", "/v1/hello", "", "");
        check(raw.find("Content-Length") == std::string::npos, "GET sends no Content-Length", __LINE__);
        check(raw.find("x-phantom-code") == std::string::npos, "no code header when there is no code",
              __LINE__);
        const auto request = ParseRequest(raw);
        check(request.ok, "GET parses", __LINE__);
        check(request.body.empty(), "GET has no body", __LINE__);
    }

    void aRequestIsParsedInPieces() {
        const auto raw = BuildRequest("POST", "/v1/bundle", "42", R"({"a":1})");
        // Everything up to the body: the headers are valid, the message is not
        // yet complete, and the server must keep reading.
        const auto headerOnly = raw.substr(0, raw.find("\r\n\r\n") + 4);
        const auto partial = ParseRequest(headerOnly);
        check(!partial.ok, "headers alone are not a whole request", __LINE__);
        check(!partial.complete, "headers alone are incomplete", __LINE__);
        check(partial.error.empty(), "an incomplete message is not an error", __LINE__);
        check(partial.required == raw.size(), "the server learns how many bytes to wait for",
              __LINE__);

        // A prefix of the body is not a whole body either.
        const auto halfBody = raw.substr(0, raw.size() - 2);
        const auto stillPartial = ParseRequest(halfBody);
        check(!stillPartial.complete, "a partial body is incomplete", __LINE__);
        check(stillPartial.required == raw.size(), "and still says how much is missing", __LINE__);
    }

    // A peer's request arrives in pieces — sometimes one byte at a time, sometimes
    // with a chunk boundary in the middle of the "\r\n\r\n". Every prefix must be
    // read as "not yet", never as "broken": the second would answer a 400 to a
    // request that was still arriving.
    void everyPrefixOfARequestIsIncompleteNotBroken() {
        const auto raw = BuildRequest("POST", "/v1/bundle", "9", R"({"name":"\u041a\u043e\u0444\u0435"})");
        for (std::size_t cut = 0; cut < raw.size(); ++cut) {
            const auto partial = ParseRequest(raw.substr(0, cut));
            check(partial.error.empty(), "a prefix is not an error", __LINE__);
            check(!partial.complete, "a prefix is not complete", __LINE__);
        }
        check(ParseRequest(raw).complete, "the whole thing is complete", __LINE__);
    }

    void oversizedAndMalformedMessagesAreRefused() {
        // A declared length past the cap is refused before anything is allocated.
        const std::string huge = "POST /v1/bundle HTTP/1.1\r\nContent-Length: 999999999\r\n\r\n";
        check(!ParseRequest(huge).ok, "a huge Content-Length is refused", __LINE__);

        const std::string garbage = "POST /v1/bundle HTTP/1.1\r\nContent-Length: abc\r\n\r\n";
        check(!ParseRequest(garbage).ok, "a non-numeric Content-Length is refused", __LINE__);

        const std::string noMethod = "HTTP/1.1\r\n\r\n";
        check(!ParseRequest(noMethod).ok, "a request line with no method is refused", __LINE__);

        const std::string weirdMethod = "DELETE /v1/bundle HTTP/1.1\r\n\r\n";
        check(!ParseRequest(weirdMethod).ok, "only GET and POST are accepted", __LINE__);

        const std::string wrongVersion = "GET /v1/hello HTTP/2.0\r\n\r\n";
        check(!ParseRequest(wrongVersion).ok, "only HTTP/1.x is accepted", __LINE__);

        const std::string relativePath = "GET v1/hello HTTP/1.1\r\n\r\n";
        check(!ParseRequest(relativePath).ok, "a path must be absolute", __LINE__);
    }

    void aResponseRoundTrips() {
        const auto raw = BuildResponse(Status::Ok, R"({"ok":true})");
        const auto response = ParseResponse(raw);
        check(response.ok, "a response parses", __LINE__);
        check(response.status == 200, "status is read", __LINE__);
        checkEqual(response.body, R"({"ok":true})", "body", __LINE__);

        const auto forbidden = ParseResponse(BuildResponse(Status::Forbidden, ""));
        check(forbidden.status == 403, "an empty body still parses", __LINE__);
        check(forbidden.body.empty(), "and stays empty", __LINE__);

        check(!ParseResponse("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\n{}").ok,
              "a truncated body is not a response", __LINE__);
        check(!ParseResponse("nonsense").ok, "a headerless answer is not a response", __LINE__);
    }

    void authorizationFollowsTheThreeCases() {
        // A code must match exactly, digit for digit.
        check(IsAuthorized("123456", "123456", false), "the right code is accepted", __LINE__);
        check(!IsAuthorized("123456", "123457", false), "a wrong code is refused", __LINE__);
        check(!IsAuthorized("123456", "12345", false), "a short code is refused", __LINE__);
        check(!IsAuthorized("123456", "1234560", false), "a long code is refused", __LINE__);
        check(!IsAuthorized("123456", "", false), "a missing code is refused", __LINE__);

        // No code set on this device is not "no code needed".
        check(!IsAuthorized("", "", false), "an unset code refuses everything", __LINE__);
        check(!IsAuthorized("", "123456", false), "an unset code refuses even a stated one", __LINE__);

        // The pairing window overrides the code for its duration, and only then.
        check(IsAuthorized("123456", "", true), "an open window accepts without a code", __LINE__);
        check(IsAuthorized("", "", true), "an open window accepts on a codeless device", __LINE__);
    }

    void codesAreDigitsOnlyAndBounded() {
        const auto generated = GeneratePairingCode();
        check(generated.size() == 6, "a generated code is six digits", __LINE__);
        check(SanitizeCode(generated) == generated, "a generated code survives sanitising", __LINE__);
        for (const char c : generated) check(c >= '0' && c <= '9', "only digits", __LINE__);

        // Typing a code with a space or a dash still works.
        checkEqual(SanitizeCode("123 456"), "123456", "spaces are ignored", __LINE__);
        checkEqual(SanitizeCode("123-456"), "123456", "dashes are ignored", __LINE__);
        // A header injection attempt must not reach the wire: only its digits
        // survive, and they cannot match a real code.
        checkEqual(SanitizeCode("12\r\nX-Evil: 1"), "121", "only digits survive", __LINE__);
        check(!IsAuthorized("12", SanitizeCode("12\r\nX-Evil: 1"), false),
              "a doctored code never matches", __LINE__);
        checkEqual(SanitizeCode("abcdef"), "", "letters are dropped", __LINE__);
        checkEqual(SanitizeCode("1234567890123"), "123456789012", "twelve digits at most", __LINE__);

        // And a code with a newline in it cannot split the request it is put in.
        const auto raw = BuildRequest("GET", "/v1/hello", "12\r\nX-Evil: 1", "");
        check(raw.find("X-Evil") == std::string::npos, "an injected header never appears", __LINE__);
        checkEqual(ParseRequest(raw).code, "121", "the digits that remain are still read", __LINE__);
    }

    void headerLookupIgnoresCaseAndSpacing() {
        const std::string headers =
            "POST /v1/bundle HTTP/1.1\r\nHost: x\r\nX-Phantom-Code:   654321  \r\n\r\n";
        checkEqual(HeaderValue(headers, "x-phantom-code"), "654321", "case and spaces", __LINE__);
        checkEqual(HeaderValue(headers, "host"), "x", "another header", __LINE__);
        checkEqual(HeaderValue(headers, "missing"), "", "an absent header is empty", __LINE__);
    }

    void statusTextCoversEveryCode() {
        for (const auto status : {Status::Ok, Status::BadRequest, Status::Forbidden,
                                  Status::NotFound, Status::PayloadTooLarge,
                                  Status::VersionMismatch, Status::ServerError}) {
            check(std::string(StatusText(status)) != "", "every status has text", __LINE__);
        }
    }
} // namespace

int main() {
    aBuiltRequestComesBackWhole();
    aGetCarriesNoBodyAndNoContentLength();
    aRequestIsParsedInPieces();
    everyPrefixOfARequestIsIncompleteNotBroken();
    oversizedAndMalformedMessagesAreRefused();
    aResponseRoundTrips();
    authorizationFollowsTheThreeCases();
    codesAreDigitsOnlyAndBounded();
    headerLookupIgnoresCaseAndSpacing();
    statusTextCoversEveryCode();

    if (failures != 0) {
        std::fprintf(stderr, "LanSyncProtocolTest: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("LanSyncProtocolTest: all checks passed\n");
    return 0;
}
