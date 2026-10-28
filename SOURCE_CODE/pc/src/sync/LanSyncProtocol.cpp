// PHANTOM LAN sync, v1 — framing and authorization. See LanSyncProtocol.h.

#include "include/sync/LanSyncProtocol.h"

#include <algorithm>
#include <cctype>
#include <random>
#include <sstream>

namespace LanSync {
    namespace {
        constexpr char kCrLf[] = "\r\n";
        constexpr char kHeaderEnd[] = "\r\n\r\n";

        std::string lower(std::string text) {
            std::transform(text.begin(), text.end(), text.begin(),
                           [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return text;
        }

        std::string trim(const std::string &text) {
            const auto first = text.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) return {};
            const auto last = text.find_last_not_of(" \t\r\n");
            return text.substr(first, last - first + 1);
        }

        // Content-Length, or -1 when absent, or -2 when present but not a number.
        long long contentLength(const std::string &rawHeaders) {
            const auto value = HeaderValue(rawHeaders, "content-length");
            if (value.empty()) return -1;
            long long parsed = 0;
            for (const char c : value) {
                if (c < '0' || c > '9') return -2;
                parsed = parsed * 10 + (c - '0');
                // Stops a long run of digits from wrapping into a small length.
                if (parsed > static_cast<long long>(kMaxBodyBytes)) return -2;
            }
            return parsed;
        }
    } // namespace

    const char *StatusText(const Status status) {
        switch (status) {
            case Status::Ok: return "OK";
            case Status::BadRequest: return "Bad Request";
            case Status::Forbidden: return "Forbidden";
            case Status::NotFound: return "Not Found";
            case Status::PayloadTooLarge: return "Payload Too Large";
            case Status::VersionMismatch: return "Conflict";
            case Status::ServerError: return "Internal Server Error";
        }
        return "Internal Server Error";
    }

    std::string HeaderValue(const std::string &rawHeaders, const std::string &name) {
        std::istringstream stream(rawHeaders);
        std::string line;
        const auto wanted = lower(name);
        // The first line is the request/status line and has no colon; the loop
        // simply finds nothing in it.
        while (std::getline(stream, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const auto colon = line.find(':');
            if (colon == std::string::npos) continue;
            if (lower(trim(line.substr(0, colon))) != wanted) continue;
            return trim(line.substr(colon + 1));
        }
        return {};
    }

    Request ParseRequest(const std::string &raw) {
        Request request;

        if (raw.size() > kMaxHeaderBytes + kMaxBodyBytes) {
            request.error = "message too large";
            return request;
        }

        const auto headerEnd = raw.find(kHeaderEnd);
        if (headerEnd == std::string::npos) {
            // Still buffering. A peer that never finishes its headers is dropped
            // by the caller's timeout, not here.
            if (raw.size() > kMaxHeaderBytes) {
                request.error = "headers too large";
                return request;
            }
            request.required = 0;
            return request;
        }
        if (headerEnd > kMaxHeaderBytes) {
            request.error = "headers too large";
            return request;
        }

        const auto headers = raw.substr(0, headerEnd);

        // "POST /v1/bundle HTTP/1.1"
        std::istringstream firstLine(headers.substr(0, headers.find(kCrLf)));
        std::string version;
        if (!(firstLine >> request.method >> request.path >> version)) {
            request.error = "malformed request line";
            return request;
        }
        if (version.rfind("HTTP/1.", 0) != 0) {
            request.error = "unsupported protocol version";
            return request;
        }
        if (request.path.empty() || request.path.front() != '/') {
            request.error = "malformed path";
            return request;
        }
        if (request.method != "GET" && request.method != "POST") {
            request.error = "unsupported method";
            return request;
        }

        const long long length = contentLength(headers);
        if (length == -2) {
            request.error = "malformed content length";
            return request;
        }
        if (length > static_cast<long long>(kMaxBodyBytes)) {
            request.error = "body too large";
            return request;
        }
        const auto declared = length < 0 ? 0 : static_cast<std::size_t>(length);

        request.required = headerEnd + 4 + declared;
        const auto available = raw.size() - (headerEnd + 4);
        if (available < declared) {
            // Headers are known and valid; the body is still arriving.
            return request;
        }

        request.body = raw.substr(headerEnd + 4, declared);
        request.code = SanitizeCode(HeaderValue(headers, kCodeHeader));
        request.ok = true;
        request.complete = true;
        return request;
    }

    std::string BuildRequest(const std::string &method, const std::string &path,
                             const std::string &code, const std::string &body) {
        const auto safeCode = SanitizeCode(code);
        std::string message = method + " " + path + " HTTP/1.1" + kCrLf;
        message += "Host: phantom" + std::string(kCrLf);
        message += "Connection: close\r\n";
        if (!safeCode.empty()) message += std::string(kCodeHeader) + ": " + safeCode + kCrLf;
        if (method == "POST") {
            message += "Content-Type: application/json" + std::string(kCrLf);
            message += "Content-Length: " + std::to_string(body.size()) + kCrLf;
        }
        message += kCrLf;
        if (method == "POST") message += body;
        return message;
    }

    std::string BuildResponse(const Status status, const std::string &body) {
        std::string message = "HTTP/1.1 " + std::to_string(static_cast<int>(status)) + " " +
                              StatusText(status) + kCrLf;
        message += "Content-Type: application/json" + std::string(kCrLf);
        message += "Content-Length: " + std::to_string(body.size()) + kCrLf;
        message += "Connection: close" + std::string(kCrLf);
        message += kCrLf;
        message += body;
        return message;
    }

    Response ParseResponse(const std::string &raw) {
        Response response;
        const auto headerEnd = raw.find(kHeaderEnd);
        if (headerEnd == std::string::npos) {
            response.error = "incomplete response";
            return response;
        }
        std::istringstream firstLine(raw.substr(0, raw.find(kCrLf)));
        std::string version;
        if (!(firstLine >> version >> response.status)) {
            response.error = "malformed status line";
            return response;
        }
        if (version.rfind("HTTP/1.", 0) != 0) {
            response.error = "unsupported protocol version";
            return response;
        }

        const auto headers = raw.substr(0, headerEnd);
        const long long length = contentLength(headers);
        const auto available = raw.size() - (headerEnd + 4);
        if (length >= 0 && static_cast<std::size_t>(length) > available) {
            response.error = "truncated body";
            return response;
        }
        response.body = raw.substr(headerEnd + 4, length >= 0 ? static_cast<std::size_t>(length)
                                                              : std::string::npos);
        response.ok = true;
        return response;
    }

    bool IsAuthorized(const std::string &expectedCode, const std::string &providedCode,
                      const bool pairingWindowOpen) {
        if (pairingWindowOpen) return true;
        if (expectedCode.empty()) return false;
        // Compared in full, without an early exit: a code is six digits, and a
        // timing signal that narrows them is worth nothing to attacker or user
        // alike, but the comparison costs nothing either.
        if (expectedCode.size() != providedCode.size()) return false;
        unsigned char difference = 0;
        for (std::size_t i = 0; i < expectedCode.size(); ++i) {
            difference |= static_cast<unsigned char>(expectedCode[i] ^ providedCode[i]);
        }
        return difference == 0;
    }

    std::string GeneratePairingCode() {
        // Six digits straight from std::random_device, with rejection sampling
        // to avoid modulo bias. No PRNG in between: an mt19937 seeded with one
        // 32-bit word is predictable after a single observed code (V2-220).
        std::random_device entropy;
        const unsigned limit = (entropy.max() / 10u) * 10u;
        auto nextDigit = [&entropy, limit]() {
            for (;;) {
                const unsigned v = entropy();
                if (v < limit) return static_cast<int>(v % 10u);
            }
        };
        std::string code;
        code.reserve(6);
        for (int i = 0; i < 6; ++i) code.push_back(static_cast<char>('0' + nextDigit()));
        return code;
    }

    std::string SanitizeCode(const std::string &code) {
        std::string safe;
        safe.reserve(std::min<std::size_t>(code.size(), 12));
        for (const char c : code) {
            if (c >= '0' && c <= '9') safe.push_back(c);
            if (safe.size() == 12) break;
        }
        return safe;
    }
} // namespace LanSync
