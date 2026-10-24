#include "include/ui/setting/dialog_vpn_settings.h"

#include "include/global/GuiUtils.hpp"
#include "include/global/Configs.hpp"
#include "include/ui/mainwindow_interface.h"
#ifdef Q_OS_WIN
#include "include/sys/windows/WinVersion.h"
#endif

#include <QCheckBox>
#include <QMessageBox>
#include <QHostAddress>
#include <QNetworkInterface>
#include <QSpinBox>


#define ADJUST_SIZE runOnThread([=,this] { adjustSize(); adjustPosition(mainwindow); }, this);

namespace {
    const QString kDefaultTunIPv4CIDR = "172.19.0.1/24";
    const QString kDefaultTunIPv6CIDR = "fdfe:dcba:9876::1/96";
    // v2: hot swap — the two values of dns_remote_upgrade_for_xray.
    const QString kDnsUpgradeAlways = "always";
    const QString kDnsUpgradeWhenXray = "when_xray";

    bool IsValidCIDR(const QString &cidr, const QAbstractSocket::NetworkLayerProtocol protocol) {
        const auto parts = cidr.trimmed().split("/");
        if (parts.size() != 2) return false;

        bool ok = false;
        const int prefix = parts[1].toInt(&ok);
        if (!ok) return false;

        QHostAddress host;
        if (!host.setAddress(parts[0].trimmed())) return false;
        if (host.protocol() != protocol) return false;

        if (protocol == QAbstractSocket::IPv4Protocol) return prefix >= 0 && prefix <= 32;
        if (protocol == QAbstractSocket::IPv6Protocol) return prefix >= 0 && prefix <= 128;
        return false;
    }
}

DialogVPNSettings::DialogVPNSettings(QWidget *parent) : QDialog(parent), ui(new Ui::DialogVPNSettings) {
    ui->setupUi(this);
    ADD_ASTERISK(this);

#ifdef Q_OS_WIN
    if (WinVersion::IsBuildNumGreaterOrEqual(BuildNumber::Windows_10_1507)) {
        ui->vpn_implementation->addItems(Configs::VPNImplementation::VPNImplementation);
        ui->vpn_implementation->setCurrentText(Configs::dataManager->settingsRepo->vpn_implementation);
    }
    else {
        ui->vpn_implementation->addItems(Configs::VPNImplementation::VPNImplementation);
        ui->vpn_implementation->setCurrentText("gvisor");
        ui->vpn_implementation->setEnabled(false);
    }
#else
    ui->vpn_implementation->addItems(Configs::VPNImplementation::VPNImplementation);
    ui->vpn_implementation->setCurrentText(Configs::dataManager->settingsRepo->vpn_implementation);
#endif
    ui->vpn_mtu->setCurrentText(Int2String(Configs::dataManager->settingsRepo->vpn_mtu));
    ui->vpn_ipv6->setChecked(Configs::dataManager->settingsRepo->vpn_ipv6);
    ui->strict_route->setChecked(Configs::dataManager->settingsRepo->vpn_strict_route);
    ui->tun_routing->setChecked(Configs::dataManager->settingsRepo->enable_tun_routing);
    ui->tun_ipv4_cidr->setText(Configs::dataManager->settingsRepo->vpn_tun_ipv4_cidr);
    ui->tun_ipv6_cidr->setText(Configs::dataManager->settingsRepo->vpn_tun_ipv6_cidr);
    ui->disable_priv_range->setChecked(Configs::dataManager->settingsRepo->disable_private_range_bypass);
    ui->auto_redirect->setChecked(Configs::dataManager->settingsRepo->vpn_auto_redirect);
    // Editable and offered as a list: the adapters present right now are the
    // useful answers, but a name typed in must survive the adapter being down
    // at the moment this dialog is opened.
    ui->default_interface->addItem("");
    for (const auto &interface: QNetworkInterface::allInterfaces()) {
        const auto flags = interface.flags();
        // Loopback and the tunnel itself are never an answer here: binding the
        // core's own egress to the tunnel it creates is a loop.
        if (flags.testFlag(QNetworkInterface::IsLoopBack)) continue;
        if (!flags.testFlag(QNetworkInterface::IsUp)) continue;
        if (interface.humanReadableName().startsWith("throne-tun")) continue;
        ui->default_interface->addItem(interface.humanReadableName());
    }
    ui->default_interface->setCurrentText(Configs::dataManager->settingsRepo->default_interface);
#ifndef Q_OS_LINUX
    ui->auto_redirect->hide();
#endif

    // v2: hot swap (docs/superpowers/specs/2026-09-14-hot-swap-design.md, 3.4/3.5)
    ui->swap_interrupt_connections->setChecked(Configs::dataManager->settingsRepo->swap_interrupt_connections);
    ui->swap_drain_seconds->setValue(Configs::dataManager->settingsRepo->swap_drain_seconds);
    ui->swap_drain_seconds->setEnabled(!Configs::dataManager->settingsRepo->swap_interrupt_connections);
    connect(ui->swap_interrupt_connections, &QCheckBox::toggled, this,
            [this](bool on) { ui->swap_drain_seconds->setEnabled(!on); });
    ui->guard_hold_timeout_sec->setValue(Configs::dataManager->settingsRepo->guard_hold_timeout_sec);
    ui->ask_before_full_restart->setChecked(Configs::dataManager->settingsRepo->ask_before_full_restart);
    ui->dns_remote_upgrade_for_xray->addItem(tr("Always"), kDnsUpgradeAlways);
    ui->dns_remote_upgrade_for_xray->addItem(tr("Only with Xray"), kDnsUpgradeWhenXray);
    ui->dns_remote_upgrade_for_xray->setCurrentIndex(
        Configs::dataManager->settingsRepo->dns_remote_upgrade_for_xray == kDnsUpgradeWhenXray ? 1 : 0);

    ADJUST_SIZE
}

DialogVPNSettings::~DialogVPNSettings() {
    delete ui;
}

void DialogVPNSettings::accept() {
    //
    auto mtu = ui->vpn_mtu->currentText().toInt();
    if (mtu > 10000 || mtu < 1000) mtu = 9000;
    const auto tunIPv4CIDR = ui->tun_ipv4_cidr->text().trimmed();
    const auto tunIPv6CIDR = ui->tun_ipv6_cidr->text().trimmed();
    if (!IsValidCIDR(tunIPv4CIDR, QAbstractSocket::IPv4Protocol)) {
        QMessageBox::warning(this, tr("Invalid Tun Address"), tr("IPv4 CIDR is invalid."));
        return;
    }
    if (!IsValidCIDR(tunIPv6CIDR, QAbstractSocket::IPv6Protocol)) {
        QMessageBox::warning(this, tr("Invalid Tun Address"), tr("IPv6 CIDR is invalid."));
        return;
    }

    Configs::dataManager->settingsRepo->vpn_implementation = ui->vpn_implementation->currentText();
    Configs::dataManager->settingsRepo->vpn_mtu = mtu;
    Configs::dataManager->settingsRepo->vpn_ipv6 = ui->vpn_ipv6->isChecked();
    Configs::dataManager->settingsRepo->vpn_strict_route = ui->strict_route->isChecked();
    Configs::dataManager->settingsRepo->enable_tun_routing = ui->tun_routing->isChecked();
    Configs::dataManager->settingsRepo->vpn_tun_ipv4_cidr = tunIPv4CIDR;
    Configs::dataManager->settingsRepo->vpn_tun_ipv6_cidr = tunIPv6CIDR;
    Configs::dataManager->settingsRepo->disable_private_range_bypass = ui->disable_priv_range->isChecked();
    Configs::dataManager->settingsRepo->vpn_auto_redirect = ui->auto_redirect->isChecked();
    Configs::dataManager->settingsRepo->default_interface = ui->default_interface->currentText().trimmed();
    // v2: hot swap
    Configs::dataManager->settingsRepo->swap_interrupt_connections = ui->swap_interrupt_connections->isChecked();
    Configs::dataManager->settingsRepo->swap_drain_seconds = ui->swap_drain_seconds->value();
    Configs::dataManager->settingsRepo->guard_hold_timeout_sec = ui->guard_hold_timeout_sec->value();
    Configs::dataManager->settingsRepo->ask_before_full_restart = ui->ask_before_full_restart->isChecked();
    Configs::dataManager->settingsRepo->dns_remote_upgrade_for_xray =
        ui->dns_remote_upgrade_for_xray->currentData().toString();
    //
    MW_dialog_message(MwMessage::UpdateSettings, {MwArg::Vpn});
    QDialog::accept();
}

void DialogVPNSettings::on_restore_default_addresses_clicked() {
    ui->tun_ipv4_cidr->setText(kDefaultTunIPv4CIDR);
    ui->tun_ipv6_cidr->setText(kDefaultTunIPv6CIDR);
}

void DialogVPNSettings::on_troubleshooting_clicked() {


    QMessageBox msg(
        QMessageBox::Information,
        tr("Troubleshooting"),
        tr("If you have trouble starting VPN, you can force reset Core process here.\n\n"
            "If still not working, see documentation for more information.\n"
            "https://matsuridayo.github.io/n-configuration/#vpn-tun"),
        QMessageBox::NoButton,
        this
    );
    msg.addButton(tr("Reset"), QMessageBox::ActionRole);
    auto cancel = msg.addButton(tr("Cancel"), QMessageBox::ActionRole);

    msg.setDefaultButton(cancel);
    msg.setEscapeButton(cancel);

    auto r = msg.exec() - 2;
    if (r == 0) {
        GetMainWindow()->StopVPNProcess();
    }
}
