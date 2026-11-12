# Performance and Architecture Audit

## 1. WAL Checkpoint Truncation Contention
- **Files:** `src/database/Database.cpp` (lines 102-122)
- **Issue:** `maybeCheckpoint` triggers `PRAGMA wal_checkpoint(TRUNCATE)` after every 10,000 writes. 
- **Risk:** Because `TRUNCATE` requires zero active readers (`openReaders == 0`), heavy read workloads cause checkpoints to be repeatedly deferred, leading to unconstrained growth of the `-wal` file.
- **Confirmation:** Confirmed.
- **Priority:** High
- **Justification:** Indefinitely deferring checkpoints under read load causes unconstrained WAL growth, risking disk space exhaustion and query slowdowns.

## 2. Frequent JSON Serialization
- **Files:** `src/database/GroupsRepo.cpp`, `src/database/ProfilesRepo.cpp`
- **Issue:** Group memberships and complex settings are stored and manipulated as JSON array strings (`profiles_json`).
- **Risk:** Repeatedly serializing and deserializing large JSON strings on every membership change creates unnecessary CPU overhead and write amplification compared to normalized relational mapping tables.
- **Confirmation:** Confirmed.
- **Priority:** Medium
- **Justification:** Serializing large lists of IDs to JSON on every small modification creates write amplification and parsing overhead.

## 3. Blocking Maintenance (`VACUUM`)
- **Files:** `src/database/Database.cpp` (line 143)
- **Issue:** `maybeVacuum` executes a full database `VACUUM` when growth thresholds are met.
- **Risk:** Although executed in a background maintenance thread, `VACUUM` is a heavy blocking operation that can contend for database access and stall concurrent operations.
- **Confirmation:** Confirmed.
- **Priority:** High
- **Justification:** Full `VACUUM` locks the entire database file exclusively, stalling all reads/writes and risking `SQLITE_BUSY` or UI freezes on the shared connection.
