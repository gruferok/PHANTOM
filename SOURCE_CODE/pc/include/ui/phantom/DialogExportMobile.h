#pragma once

#include <QDialog>

#include "include/configs/export/MobileBundle.h"

class QListWidget;
class QPlainTextEdit;

// "Export to phone": pick subscriptions, route profiles and service checks and
// hand them to PHANTOM Mobile as a phantom://bundle link or a .phantom file.
// Serialisation lives in Configs::Export (MobileBundle.cpp); this only gathers
// the selection from the database and delivers the result.
class DialogExportMobile : public QDialog {
    Q_OBJECT

public:
    explicit DialogExportMobile(QWidget* parent = nullptr);

private:
    void buildUi();
    void fillLists();
    [[nodiscard]] Configs::Export::MobileBundleOptions selection() const;
    // Builds the bundle from the current selection, logs the summary and shows
    // what was left out. Nullopt when nothing is selected.
    std::optional<Configs::Export::MobileBundleResult> exportSelection();
    void copyLink();
    void saveFile();

    QListWidget* groups_ = nullptr;
    QListWidget* routes_ = nullptr;
    QListWidget* checks_ = nullptr;
    QPlainTextEdit* report_ = nullptr;
};
