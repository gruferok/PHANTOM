# GeoIP and Geosite Subsystem Audit

## 1. Lack of Integrity Verification for Geo-Assets (Security)
- **Files:** `src/ui/setting/dialog_basic_settings.cpp` (lines 504-529), `src/ui/mainWindow/mainwindow_profile_lifecycle.cpp` (lines 145-175)
- **Issue:** The application downloads `geoip.dat` and `geosite.dat` files based on configured URLs without validating their integrity (e.g., via SHA256 checksum) post-download.
- **Risk:** Unlike Zapret binaries which enforce strict checksum verification, geo-assets lack integrity checks, creating a potential vulnerability point if a download source is compromised.

## 2. Brittle File Identification and Hardcoding
- **Files:** `src/ui/mainWindow/mainwindow_profile_lifecycle.cpp` (lines 115-116), `src/ui/setting/dialog_basic_settings.cpp` (lines 516-529)
- **Issue:** The application strictly assumes local filenames `geoip.dat` and `geosite.dat` regardless of source URL parameters or custom asset structures.
- **Risk:** Custom download URLs providing alternative naming structures or bundled files can cause the application to misidentify, overwrite, or fail to load assets correctly.
