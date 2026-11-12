#pragma once

// PHANTOM LAN sync, v1 — the wire format, with no Qt and no network in it.
//
// Two PHANTOM instances on the same local network exchange the same bundle the
// "Export to phone" dialog already produces (DOCUMENTATION/BUNDLE_SPEC_V1.md),
// so the payload format has one definition rather than two. What this file owns
// is everything around that payload: the HTTP framing, the pairing code, and the
// rules that decide whether one device may read another's subscriptions.
//
// Deliberately plain C++ and not Qt types, for the same reason as ChainPicker:
// framing and authorization are the parts that can be wrong, and a test for them
// then needs nothing but a compiler. DOCUMENTATION/LAN_SYNC.md is the readable
// version of the same contract.

#include <cstddef>
#include <string>

namespace LanSync {
    // Bumped when a change would make an older peer misread a newer one. A peer
    // whose version is lower still syncs: the bundle carries its own version, and
    // this one only guards the transport.
    inline constexpr int kProtocolVersion = 1;

    // Arbitrary but fixed, so two devices that both just started find each other
    // without any configuration. The port only carries beacons; the bundle moves
    // over an ephemeral TCP port advertised in them.
    inline constexpr int kDefaultUdpPort = 39371;

    // A bundle is a JSON document of subscriptions and rules — kilobytes, not
    // megabytes. The cap exists so a malformed or hostile Content-Length cannot
    // make a peer allocate without bound.
    inline constexpr std::size_t kMaxBodyBytes = 16u * 1024u * 1024u;
    // Enough for every header either side sends, with room for a proxy in front.
    inline constexpr std::size_t kMaxHeaderBytes = 16u * 1024u;

    // The value of the `app` field in a beacon. Anything else on the UDP port is
    // somebody else's protocol and is ignored rather than logged.
    inline constexpr char kAppTag[] = "phantom-lan-sync";

    // Header carrying the pairing code. A header rather than a query parameter
    // because query strings end up in logs far more readily than headers do.
    inline constexpr char kCodeHeader[] = "x-phantom-code";

    enum class Status {
        Ok = 200,
        BadRequest = 400,
        Forbidden = 403,
        NotFound = 404,
        PayloadTooLarge = 413,
        VersionMismatch = 409,
        ServerError = 500,
    };

    const char *StatusText(Status status);

    // One parsed request. `complete` is false while the body still has to arrive,
    // in which case `required` is the total byte count the message needs — the
    // server keeps reading until it has that many.
    struct Request {
        bool ok = false;
        bool complete = false;
        std::size_t required = 0;
        std::string method;
        std::string path;
        std::string code;
        std::string body;
        std::string error;
    };

    struct Response {
        bool ok = false;
        int status = 0;
        std::string body;
        std::string error;
    };

    // Parses as much of a request as has arrived. `raw` may be a prefix of the
    // message: the caller appends more bytes and calls again with the same buffer.
    Request ParseRequest(const std::string &raw);

    // A complete request, headers and body. `code` may be empty; whether that is
    // acceptable is decided by IsAuthorized, not here.
    std::string BuildRequest(const std::string &method, const std::string &path,
                             const std::string &code, const std::string &body);

    // Always answers with `Content-Length` and `Connection: close`, so a reader
    // knows where the message ends without a chunked decoder.
    std::string BuildResponse(Status status, const std::string &body);

    Response ParseResponse(const std::string &raw);

    // Whether a request may be served.
    //
    // Three cases, in this order: an open pairing window (the user pressed
    // "allow" on this device) lets anything on the network through for its
    // duration; otherwise an expected code must match exactly; a device with no
    // code set at all refuses everything, because "no code" is not "no need for
    // one" — it is a device whose owner has not decided yet.
    bool IsAuthorized(const std::string &expectedCode, const std::string &providedCode,
                      bool pairingWindowOpen);

    // Six digits, from the system's random source. Six is the whole security
    // budget of the code, which is why the window above is time-limited and the
    // comparison is exact.
    std::string GeneratePairingCode();

    // Digits are extracted, at most 12 of them: a code arrives from a text field
    // and from a header, and anything else — CR/LF above all — must not reach the
    // wire. Extraction rather than rejection also means a code typed as "123 456"
    // or "123-456" still matches, while a value with a newline in it turns into
    // digits that cannot match a real code and is refused.
    std::string SanitizeCode(const std::string &code);

    // Case-insensitive header lookup on a raw header block, for the callers that
    // need a header that is not the pairing code.
    std::string HeaderValue(const std::string &rawHeaders, const std::string &name);
} // namespace LanSync
