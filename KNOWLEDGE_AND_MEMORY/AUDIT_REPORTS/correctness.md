# Correctness, Transactions, and Error Handling Audit

## 1. Swallowed Batch Errors
- **Files:** `src/database/Database.cpp` (batch methods)
- **Issue:** Batch execution methods catch exceptions internally and report them via `NotifyError`, but do not rethrow them (`rethrow`).
- **Risk:** Callers cannot programmatically determine whether a batch write succeeded, partially failed, or completely failed.
- **Confirmation:** Confirmed.
- **Priority:** High
- **Justification:** Swallowing exceptions silently prevents callers from handling batch write failures or knowing whether data was persisted.

## 2. Multi-Repository Atomic Transactions
- **Files:** `src/database/ProfilesRepo.cpp`, `src/database/GroupsRepo.cpp`
- **Issue:** Operations updating entities across multiple tables/repositories (such as adding a profile and updating its group membership) execute as separate non-transactional statements.
- **Risk:** An interruption or exception midway can leave the database in an inconsistent state (e.g., orphan records or mismatched membership metadata).
- **Confirmation:** Confirmed.
- **Priority:** High
- **Justification:** Lack of cross-repo transactions leaves tables desynchronized if crashes or errors occur mid-operation.

## 3. Dynamic SQL Construction for `IN` Clauses
- **Files:** `src/database/Database.cpp`, `src/database/ProfilesRepo.cpp`, `src/database/RoutesRepo.cpp`
- **Issue:** Large ID lists are formatted into comma-separated SQL strings dynamically (e.g., `WHERE id IN (1,2,3,...)`).
- **Risk:** While safe from SQL injection when using integer IDs, generating massive query strings defeats SQLite statement caching and increases parsing overhead.
- **Confirmation:** Confirmed.
- **Priority:** Medium
- **Justification:** Defeats prepared statement caching in SQLite, increasing CPU parsing overhead for large ID batches.

## 4. Unhandled Exceptions in Blacklist Batch Insertions
- **Files:** `src/database/BlacklistRepo.cpp` (`AddBatch`)
- **Issue:** `AddBatch` executes batch SQL strings directly via `db.exec(sql)` without wrapping in a `try-catch` block.
- **Risk:** Uncaught exceptions propagate directly to callers, risking unhandled crashes if callers are not exception-safe.
- **Confirmation:** Confirmed.
- **Priority:** High
- **Justification:** Uncaught database exceptions will crash the application if callers do not catch them upstream.
