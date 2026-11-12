#pragma once

#include "include/testing/pipeline/PipelineRunner.h"

#include <QDialog>

class QTableWidget;

// Shows the per-stage and per-profile outcome of a non-destructive run. All
// listed profiles remain in their groups; the markers are the durable verdict.
class DialogPipelineReport : public QDialog {
    Q_OBJECT

public:
    explicit DialogPipelineReport(const Configs::PipelineReport& report, QWidget* parent = nullptr);

private:
    void buildStageTable(QTableWidget* table) const;
    void buildRejectedTable(QTableWidget* table) const;

    Configs::PipelineReport report_;
    QTableWidget* rejectedTable_ = nullptr;
};
