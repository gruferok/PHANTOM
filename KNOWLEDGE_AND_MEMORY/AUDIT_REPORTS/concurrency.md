# Concurrency and Threading Audit

## 1. Missing Connection-Level Mutex
- **Files:** `include/database/Database.h`, `src/database/Database.cpp`
- **Issue:** The `Database` class wraps a single `SQLite::Database db` instance shared across all repositories (`ProfilesRepo`, `GroupsRepo`, `RoutesRepo`, `SettingsRepo`, etc.). Access occurs concurrently from the UI thread and background worker threads.
- **Risk:** SQLite connection handles are not thread-safe for concurrent query execution and statement preparation without external synchronization on the connection handle. This risks data races and `SQLITE_BUSY` errors.
- **Confirmation:** Confirmed.
- **Priority:** High
- **Justification:** The `Database` class manages a single shared SQLite connection without any mutex serialization. Concurrent access across UI/background threads triggers data races and `SQLITE_MISUSE`.

## 2. Reader Counter Leak (`openReaders`)
- **Files:** `include/database/Database.h` (lines 181-189)
- **Issue:** In `Database::query0`, `openReaders.fetch_add(1)` is called immediately after statement creation, prior to `bindArgs(...)`.
- **Risk:** If `bindArgs(...)` throws an exception, `StatementPtr` has not yet taken ownership, meaning `StatementReleaser` never runs, permanently incrementing `openReaders` and blocking WAL checkpoints.
- **Confirmation:** Refuted.
- **Priority:** N/A
- **Justification:** RAII and `StatementReleaser` correctly handle decrementing `openReaders` during exception stack unwinding, preventing the leak.

## 3. Thread Thrashing in ProfilesRepo
- **Files:** `src/database/ProfilesRepo.cpp` (lines 546, 593)
- **Issue:** `SaveTraffic` and `SaveBatch` spawn a brand new `std::thread` via `runOnNewThread` on every single invocation.
- **Risk:** Under high traffic updates or bulk profile saves, spawning threads ad-hoc causes severe system thrashing and potential thread exhaustion.
- **Confirmation:** Confirmed.
- **Priority:** High
- **Justification:** Spawning new OS threads (`QThread`) frequently for high-frequency traffic updates causes excessive CPU/memory overhead and context switching.
