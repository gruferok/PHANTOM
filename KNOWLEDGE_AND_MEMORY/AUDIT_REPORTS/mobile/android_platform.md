# Android Platform & Service Architecture Audit

## 1. Network Domain Resolution & DNS Handling
- **Files:** `mobile/service/src/main/kotlin/app/phantom/service/AndroidPlatform.kt`, recent commit `f8d6e2ba` (`fix(mobile): resolve server domains through Android, not /etc/resolv.conf`)
- **Issue:** Previous implementations attempted DNS resolution via standard Linux/Bionic `/etc/resolv.conf` mechanisms inside the tunnel service, which fails on modern Android sandbox environments.
- **Positive:** Addressed by routing domain resolution through Android's system APIs rather than raw file lookups.

## 2. Foreground Service Lifecycle and File Descriptors
- **Files:** `mobile/service/src/main/kotlin/app/phantom/service/`
- **Issue:** Tunnel file descriptor (`fd`) management and foreground service lifecycle notifications must strictly adhere to Android 14+ background execution limits.
- **Risk:** Unhandled socket protection or missing foreground service type declarations (`VpnService`) can trigger `ForegroundServiceStartNotAllowedException` on Android 14+.
