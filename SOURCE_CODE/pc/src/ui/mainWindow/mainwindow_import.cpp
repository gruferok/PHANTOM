#include "include/ui/mainwindow.h"

#include "include/configs/import/NekoRayImport.h"
#include "include/ui/phantom/DialogExportMobile.h"
#include "include/global/Configs.hpp"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QLabel>
#include <QVBoxLayout>

void MainWindow::on_menu_import_nekoray_triggered() {
    const QString configDir = QFileDialog::getExistingDirectory(
        this, tr("Select the NekoRay or NekoBox config folder"), QString());
    if (configDir.isEmpty()) return;

    // Asked before anything is touched, because the two halves have very
    // different blast radii: route profiles are added alongside what exists,
    // while settings overwrite what is already configured here.
    QDialog options(this);
    options.setWindowTitle(tr("Import from NekoRay"));
    auto* layout = new QVBoxLayout(&options);
    layout->addWidget(new QLabel(tr("Importing from:\n%1").arg(configDir), &options));

    auto* settingsBox = new QCheckBox(tr("Application and routing settings"), &options);
    settingsBox->setChecked(true);
    settingsBox->setToolTip(tr("Overwrites the matching settings in PHANTOM."));
    layout->addWidget(settingsBox);

    auto* routesBox = new QCheckBox(tr("Route profiles"), &options);
    routesBox->setChecked(true);
    routesBox->setToolTip(tr("Added as new profiles; nothing existing is replaced."));
    layout->addWidget(routesBox);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &options);
    connect(buttons, &QDialogButtonBox::accepted, &options, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &options, &QDialog::reject);
    layout->addWidget(buttons);

    if (options.exec() != QDialog::Accepted) return;
    if (!settingsBox->isChecked() && !routesBox->isChecked()) return;

    const auto result = Configs::ImportNekoRayConfig(configDir, settingsBox->isChecked(),
                                                     routesBox->isChecked());
    if (!result.ok()) {
        MessageBoxWarning(software_name, result.error);
        return;
    }

    QString summary = tr("Settings changed: %1\nRoute profiles added: %2")
                          .arg(result.settingsChanged)
                          .arg(result.routeProfilesAdded);
    if (result.settingsChanged == 0 && result.routeProfilesAdded == 0) {
        // The common outcome for a stock NekoRay install, and one worth stating
        // plainly: an import that changed nothing looks like an import that
        // failed.
        summary = tr("Nothing needed importing - everything already matches PHANTOM's settings.");
    }
    for (const auto& note : result.notes) summary += "\n\n" + note;

    MessageBoxInfo(software_name, summary);
    MW_show_log("[import] " + summary.replace('\n', ' '));
    refresh_proxy_list();
}

void MainWindow::on_menu_export_mobile_triggered() {
    DialogExportMobile dialog(this);
    dialog.exec();
}
