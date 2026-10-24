# Configuration Subsystem Audit

## 1. Parsing Robustness and Defensive Coding
- **Files:** `src/configs/sub/clash.cpp`
- **Issue:** The `load_opt` template verifies key existence but not type, risking exceptions during YAML parsing if the node type is unexpected (e.g., sequence vs. string).
- **Issue:** `std::stoi` parsing errors in `from_node` are caught and silently masked by setting the value to `0`, which can lead to unpredictable application behavior.
- **Files:** `src/configs/common/utils.cpp`
- **Issue:** `parseHeaderPairs` returns an empty `QStringList` if input parsing fails due to malformed quotes, causing silent failures instead of reporting errors.

## 2. Complexity and Edge Cases
- **Files:** `src/configs/generate.cpp`
- **Issue:** The CIDR parsing and IP prefix manipulation logic is complex and sensitive to boundary conditions (e.g., mixed IPv4/IPv6). It requires comprehensive unit testing.
- **Issue:** Dependency on `QDir::currentPath()` for `directDomainsRuleSetPath` makes configuration generation brittle if the working directory changes.
- **Issue:** `failed()` helper logs errors but does not stop execution, potentially allowing partially invalid configurations to be used by the core.
- **Issue:** Missing range validation for `bridge.port`, risking injection of invalid port numbers into `sing-box`/`Xray` configs.
- **Files:** `src/configs/common/utils.cpp`
- **Issue:** `useXrayVless` performs case-sensitive checks on protocol parameters (e.g., `type=XHTTP`), failing when inputs use different casing.
- **Files:** `src/configs/zapret/ZapretManager.cpp`
- **Issue:** `--new` separator is skipped if `tcpPorts` is empty but `udpPorts` is configured, risking malformed `winws` command lines.

## 3. Performance and Maintainability
- **Files:** `src/configs/sub/GroupUpdater.cpp`
- **Issue:** `RawUpdater::update` utilizes a long sequence of $O(N)$ `startsWith()` calls to identify protocols. As the supported protocol list expands, this approach will degrade in performance and maintainability. Consider a `QHash` or map-based dispatcher.
- **Files:** `src/configs/zapret/ZapretManager.cpp`
- **Issue:** `ExcludedAddresses()` performs synchronous DNS resolution via `QHostInfo::fromName(server)`, causing potential UI freezes if called from the main thread.

## 4. Security Practices
- **Files:** `src/configs/zapret/ZapretManager.cpp`
- **Positive:** The implementation correctly enforces SHA256 checksum verification for all downloaded binaries, a critical security measure against supply-chain compromise.
- **Issue:** Manual string concatenation for `WinDivert` filter construction risks command injection if future parameters are derived from user input.
