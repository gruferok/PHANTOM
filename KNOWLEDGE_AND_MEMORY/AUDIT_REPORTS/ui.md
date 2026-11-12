## UI and Lifecycle Bugs
- **Files:** `src/ui/mainWindow/TestRunner.cpp`
- **Issue:** Thread-unsafe UI updates from background poller (`ResultPoller`) and unbounded thread spawning via `runOnNewThread`.
- **Risk:** Qt UI updates from non-GUI threads cause data races/crashes; ad-hoc thread spawning causes thrashing.
- **Confirmation:** Confirmed.
- **Priority:** High
- **Justification:** Updating widgets from background threads violates Qt's threading model, and uncontrolled thread spawning exhausts resources.

- **Files:** `src/ui/mainWindow/TestRunner.cpp`
- **Issue:** Potential lifetime issues in `ResultSink` shared across concurrent background probes.
- **Risk:** Dangling references in lambdas during rapid test aborts/session resets.
- **Confirmation:** Confirmed.
- **Priority:** Medium
- **Justification:** Concurrent access/delayed destruction can lead to synchronization issues or dangling references during session lifecycle changes.

- **Files:** `src/ui/mainWindow/mainwindow_profiles.cpp` (`MainWindow::on_menu_remove_invalid_triggered`)
- **Issue:** Potential deadlock due to recursive locking of a non-recursive `QMutex` (`mu`).
- **Risk:** Self-deadlock freezing the main GUI thread.
- **Confirmation:** Confirmed.
- **Priority:** High
- **Justification:** Deadlocking the main GUI thread freezes the entire application interface when a user triggers the removal of invalid profiles.

