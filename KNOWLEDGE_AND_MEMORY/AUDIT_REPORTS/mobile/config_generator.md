# Mobile Configuration Generator Audit

## 1. Outbound & Rule Generation Robustness
- **Files:** `mobile/config/src/main/kotlin/app/phantom/config/gen/ConfigGenerator.kt`, `Outbounds.kt`, `Rules.kt`, `Dns.kt`
- **Issue:** Configuration generation constructs JSON representations for `sing-box` and `Xray` cores. Fallback values for ports (e.g., `port = parsed.port ?: 443`) are hardcoded without validating port range bounds (`1` to `65535`).
- **Risk:** Out-of-range port numbers in server specifications can lead to core initialization failures or invalid generated JSON configurations.

## 2. Core Selection Logic
- **Files:** `mobile/config/src/main/kotlin/app/phantom/config/parse/VlessParser.kt`, `XrayBridge.kt`
- **Issue:** Routing decisions between `sing-box` and `Xray` depend strictly on transport matching (e.g., `xhttp` routes to Xray). Other transport combinations rely on default `sing-box` behavior.
- **Risk:** Future introduction of core-specific transport features requires careful alignment between parser logic and bridge capabilities.
