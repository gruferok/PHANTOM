#pragma once

#include "include/testing/pipeline/PipelineRunner.h"

#include <QDialog>

class QTableWidget;

// Shows what a pipeline run did and offers to undo the part that removed
// things. A filter that cannot be inspected or reversed is one nobody should
// point at a subscription they depend on, so the report is part of the feature
// rather than a nicety bolted on after it.
class DialogPipelineReport : public QDialog {
    Q_OBJECT

public:
    explicit DialogPipelineReport(const Configs::PipelineReport& report, QWidget* parent = nullptr);

private:
    void buildStageTable(QTableWidget* table) const;
    void buildRejectedTable(QTableWidget* table) const;
    void restoreSelected();

    Configs::PipelineReport report_;
    QTableWidget* rejectedTable_ = nullptr;
};
