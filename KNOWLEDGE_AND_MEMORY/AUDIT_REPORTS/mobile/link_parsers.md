# Mobile Link Parsers Audit

## 1. URL Decoding and Parameter Edge Cases
- **Files:** `mobile/config/src/main/kotlin/app/phantom/config/parse/*.kt`
- **Issue:** Several link parsers (e.g. `VlessParser`, `TrojanParser`, `TuicParser`, `Hysteria2Parser`, `ShadowsocksParser`) rely on custom URL helper methods (`parseUrl`, `decodeBase64`) for parsing protocol links.
- **Risk:** Malformed base64 encoding in legacy SIP002 Shadowsocks links (`ss://`) returns `null` silently rather than throwing a descriptive parsing exception or diagnostic error.

## 2. VMess Parser Fragment Failure
- **Files:** `mobile/config/src/main/kotlin/app/phantom/config/parse/VmessParser.kt` (line 15)
- **Issue:** `VmessParser` passes the entire substring following `"vmess://"` directly to base64 decoding without stripping URL fragments (`#name`). If a VMess link contains a fragment, the `#` character causes `decodeBase64` to throw an `IllegalArgumentException` and return `null`.

## 3. URL Decoding Plus-Sign (`+`) Handling
- **Files:** `mobile/config/src/main/kotlin/app/phantom/config/parse/LinkParser.kt` (line 174)
- **Issue:** `percentDecode` replaces all `+` characters with `%2B` before calling `URLDecoder.decode`, preventing standard URL query parameter space encoding (`+` representing space) from being decoded correctly.

## 4. Lack of Port Range Validation
- **Files:** `mobile/config/src/main/kotlin/app/phantom/config/parse/LinkParser.kt` (lines 145–153)
- **Issue:** Ports are parsed via `.toIntOrNull()` without bounds checking (`1` to `65535`). Invalid port numbers are accepted into `ServerSpec.port` and written directly into core configurations.
