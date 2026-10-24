# Database Subsystem Audit Summary

This folder contains the comprehensive multi-agent code review reports for the database layer (`src/database/` and `include/database/`) of PHANTOM.

## Key Findings Overview
1. **Critical Concurrency Risk:** Unsynchronized shared `SQLite::Database` connection across multiple threads and repositories.
2. **Resource Leak in Reader Tracking:** `openReaders` counter incremented before binding arguments, causing permanent reader leaks if binding throws.
3. **Thread Thrashing:** `ProfilesRepo` spawns a new `std::thread` for every traffic save or batch save operation.
4. **Swallowed Errors:** Batch operations catch and log exceptions internally without rethrowing, masking failures from callers.
5. **WAL Checkpoint Contention:** `PRAGMA wal_checkpoint(TRUNCATE)` can starve under heavy read loads, causing WAL file growth.
6. **JSON Overhead:** Group memberships serialized and deserialized repeatedly as JSON arrays rather than normalized relational mapping tables.
