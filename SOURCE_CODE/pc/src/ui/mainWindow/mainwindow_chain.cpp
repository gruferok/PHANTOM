// v2: chain editor — checking a chain before it is saved.
//
// The dialog owns the hop list, the runner owns the core, and this is the seam
// between them: one place that knows a probe may be asked for while the test
// runner is missing (early start-up) and that the reply is a plain callback.

#include "include/ui/mainwindow_interface.h"

#include "include/ui/mainWindow/TestRunner.h"

void MainWindow::chain_probe(const QList<int> &hopIDs,
                             const std::function<void(bool, int, const QString &)> &done) {
    if (testRunner == nullptr) {
        if (done) done(false, 0, tr("the test runner is not ready yet"));
        return;
    }
    testRunner->runChainProbe(hopIDs, [done](const TestRunner::ChainProbeResult &result) {
        if (done) done(result.ran, result.latencyMs, result.error);
    });
}
