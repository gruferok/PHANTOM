#pragma once

#include <include/configs/outbounds/tailscale.h>
#include <include/configs/outbounds/wireguard.h>

#include "include/configs/common/Outbound.h"
#include "include/configs/outbounds/anyTLS.h"
#include "include/configs/outbounds/mieru.h"
#include "include/configs/outbounds/direct.h"
#include "include/configs/outbounds/chain.h"
#include "include/configs/outbounds/autoselector.h"
#include "include/configs/outbounds/custom.h"
#include "include/configs/outbounds/extracore.h"
#include "include/configs/outbounds/socks.h"
#include "include/configs/outbounds/http.h"
#include "include/configs/outbounds/hysteria.h"
#include "include/configs/outbounds/shadowsocks.h"
#include "include/configs/outbounds/ssh.h"
#include "include/configs/outbounds/trojan.h"
#include "include/configs/outbounds/tuic.h"
#include "include/configs/outbounds/juicity.h"
#include "include/configs/outbounds/trusttunnel.h"
#include "include/configs/outbounds/naive.h"
#include "include/configs/outbounds/shadowtls.h"
#include "include/configs/outbounds/vless.h"
#include "include/configs/outbounds/vmess.h"
#include "include/configs/outbounds/xrayVless.h"

#include "include/global/CountryHelper.hpp"
#include "include/database/entities/ProfileTestMarker.h"

#include <QHash>
#include <QMutex>

namespace Configs {
    class Profile {
    public:
        QString type;
        QString name;

        int id = -1;
        int gid = 0;
        int latency = 0;
        // Unix seconds when `latency` was measured; 0 = unknown/never. Lets a
        // consumer decide whether a stored result is still worth trusting.
        qint64 latency_at = 0;
        QString dl_speed;
        QString ul_speed;
        // v2: pipeline speed floor. The same measurement as dl_speed/ul_speed, in
        // bytes per second, so a stage can compare it with a threshold instead of
        // parsing a formatted string back into a number. 0 = never measured,
        // -1 = the test ran and failed, mirroring `latency`.
        qint64 dl_bps = 0;
        qint64 ul_bps = 0;
        QString test_country;
        std::shared_ptr<Configs::outbound> outbound;

        qint64 traffic_downlink = 0;
        qint64 traffic_uplink = 0;

        QString ip_out;

        QString runningCountryInfo; // volatile, not saved to db

        Profile() = default;
        Profile(Configs::outbound *outbound, const QString &type_);

        void ClearTestResults();

        // Always set latency through here: it stamps latency_at, which is what
        // lets consumers judge whether a stored result is still fresh.
        void SetLatency(int ms);

        [[nodiscard]] QString DisplayTestResult() const;

        // Marker access is snapshot-based: pipeline workers may record a result
        // while the table is painting another one.
        [[nodiscard]] QHash<QString, ProfileTestMarker> TestMarkers() const;
        [[nodiscard]] ProfileTestMarker TestMarker(const QString& stageID) const;
        [[nodiscard]] bool HasTestMarker(const QString& stageID) const;
        void SetTestMarker(const ProfileTestMarker& marker);
        void ClearTestMarkers();
        [[nodiscard]] QString DisplayTestMarkers() const;

        [[nodiscard]] QColor DisplayLatencyColor() const;

        [[nodiscard]] QString DisplayTraffic() const;
        void ResetTraffic();

        [[nodiscard]] Configs::socks *Socks() const {
            return dynamic_cast<Configs::socks *>(outbound.get());
        };

        [[nodiscard]] Configs::http *Http() const {
            return dynamic_cast<Configs::http *>(outbound.get());
        };

        [[nodiscard]] Configs::shadowsocks *ShadowSocks() const {
            return dynamic_cast<Configs::shadowsocks *>(outbound.get());
        };

        [[nodiscard]] Configs::vmess *VMess() const {
            return dynamic_cast<Configs::vmess *>(outbound.get());
        };

        [[nodiscard]] Configs::Trojan *Trojan() const {
            return dynamic_cast<Configs::Trojan *>(outbound.get());
        };

        [[nodiscard]] Configs::vless *VLESS() const {
            return dynamic_cast<Configs::vless *>(outbound.get());
        };

        [[nodiscard]] Configs::xrayVless *XrayVLESS() const {
            return dynamic_cast<Configs::xrayVless *>(outbound.get());
        }

        [[nodiscard]] Configs::anyTLS *AnyTLS() const {
            return dynamic_cast<Configs::anyTLS *>(outbound.get());
        };

        [[nodiscard]] Configs::mieru *Mieru() const {
            return dynamic_cast<Configs::mieru *>(outbound.get());
        };

        [[nodiscard]] Configs::hysteria *Hysteria() const {
            return dynamic_cast<Configs::hysteria *>(outbound.get());
        };

        [[nodiscard]] Configs::ssh *SSH() const {
            return dynamic_cast<Configs::ssh *>(outbound.get());
        };

        [[nodiscard]] Configs::tailscale *Tailscale() const {
            return dynamic_cast<Configs::tailscale *>(outbound.get());
        };

        [[nodiscard]] Configs::tuic *TUIC() const {
            return dynamic_cast<Configs::tuic *>(outbound.get());
        };

        [[nodiscard]] Configs::juicity *Juicity() const {
            return dynamic_cast<Configs::juicity *>(outbound.get());
        };

        [[nodiscard]] Configs::trusttunnel *TrustTunnel() const {
            return dynamic_cast<Configs::trusttunnel *>(outbound.get());
        };

        [[nodiscard]] Configs::naive *Naive() const {
            return dynamic_cast<Configs::naive *>(outbound.get());
        };

        [[nodiscard]] Configs::shadowtls *ShadowTLS() const {
            return dynamic_cast<Configs::shadowtls *>(outbound.get());
        };

        [[nodiscard]] Configs::wireguard *Wireguard() const {
            return dynamic_cast<Configs::wireguard *>(outbound.get());
        };

        [[nodiscard]] Configs::Custom *Custom() const {
            return dynamic_cast<Configs::Custom *>(outbound.get());
        };

        [[nodiscard]] Configs::chain *Chain() const {
            return dynamic_cast<Configs::chain *>(outbound.get());
        };

        [[nodiscard]] Configs::autoSelector *AutoSelector() const {
            return dynamic_cast<Configs::autoSelector *>(outbound.get());
        };

        [[nodiscard]] Configs::direct *Direct() const {
            return dynamic_cast<Configs::direct *>(outbound.get());
        };

        [[nodiscard]] Configs::extracore *ExtraCore() const {
            return dynamic_cast<Configs::extracore *>(outbound.get());
        };

    private:
        mutable QMutex testMarkersMutex_;
        QHash<QString, ProfileTestMarker> testMarkers_;
    };
    class ProfileFilter {
    public:
        static void Uniq(
            const QList<std::shared_ptr<Profile>> &in,
            QList<std::shared_ptr<Profile>> &out,
            bool keep_last = false, // def keep first
            bool ignoreMetadata = true
        );

        static void Common(
            const QList<std::shared_ptr<Profile>> &src,
            const QList<std::shared_ptr<Profile>> &dst,
            QList<std::shared_ptr<Profile>> &outSrc,
            QList<std::shared_ptr<Profile>> &outDst,
            bool ignoreMetadata = true
        );

        static void OnlyInSrc(
            const QList<std::shared_ptr<Profile>> &src,
            const QList<std::shared_ptr<Profile>> &dst,
            QList<std::shared_ptr<Profile>> &out,
            bool ignoreMetadata = true
        );

        static void OnlyInSrc_ByPointer(
            const QList<std::shared_ptr<Profile>> &src,
            const QList<std::shared_ptr<Profile>> &dst,
            QList<std::shared_ptr<Profile>> &out);

        static void ChangedByIdentity(
            QList<std::shared_ptr<Profile>> &src,
            QList<std::shared_ptr<Profile>> &dst,
            QList<std::shared_ptr<Profile>> &changedSrc,
            QList<std::shared_ptr<Profile>> &changedDst);

        // v2: subscription blacklist
        // What "the same server, possibly reconfigured" means: type plus the
        // outbound's identity (address, port, TLS/transport identity). Already
        // the key ChangedByIdentity matches a refresh against the old list on,
        // and now also the key the subscription blacklist is stored under - a
        // provider renaming a server must not unblock it, while a different
        // configuration on the same host stays a different server.
        [[nodiscard]] static QString IdentityKey(const std::shared_ptr<Profile> &ent);
    };
} // namespace Configs
