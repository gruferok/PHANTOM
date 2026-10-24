#pragma once

#ifndef Q_MOC_RUN
#include <core/server/gen/libcore.pb.h>
#endif
#include <QString>

class QLocalSocket;

namespace API {
    class Client {
    public:
        Client();

        ~Client();

        // Adopt a freshly connected socket, replacing any previous
        // connection. The Client itself is long-lived and never recreated.
        void Reconnect(QLocalSocket *socket);

        // QString returns is error string

        QString Start(bool *rpcOK, const libcore::LoadConfigReq &request);

        QString Stop(bool *rpcOK);

        libcore::QueryStatsResp QueryStats();

        // coreError (optional): on RPC failure, receives the core's error message
        // so callers can react to it (e.g. missing Xray geo assets) rather than
        // silently dropping the failed test.
        libcore::TestResp Test(bool *rpcOK, const libcore::TestReq &request, QString *coreError = nullptr);

        void StopTests(bool *rpcOK);

        libcore::QueryURLTestResponse QueryURLTest(bool *rpcOK);

        libcore::IPTestResp IPTest(bool *rpcOK, const libcore::IPTestRequest &request, QString *coreError = nullptr);

        libcore::QueryIPTestResponse QueryIPTest(bool *rpcOK);

        libcore::ServiceTestResp ServiceTest(bool *rpcOK, const libcore::ServiceTestRequest &request, QString *coreError = nullptr);

        libcore::QueryServiceTestResponse QueryServiceTest(bool *rpcOK);

        QString SetSystemDNS(bool *rpcOK, bool clear) const;

        [[nodiscard]] libcore::QueryConnectionsResp QueryConnections() const;

        // isXray selects the validating core: false (default) validates a
        // sing-box config, true validates an Xray-format config.
        QString CheckConfig(bool *rpcOK, const QString& config, bool isXray = false) const;

        bool IsPrivileged(bool *rpcOK) const;

        libcore::SpeedTestResponse SpeedTest(bool *rpcOK, const libcore::SpeedTestRequest &request, QString *coreError = nullptr);

        libcore::QuerySpeedTestResponse QueryCurrentSpeedTests(bool *rpcOK);

        libcore::QueryCountryTestResponse QueryCountryTestResults(bool *rpcOK);

        libcore::GenWgKeyPairResponse GenWgKeyPair(bool *rpcOK);

        // Empty name = the OS has no default route. A local, censorship-proof
        // way to tell "my network died" from "the servers died".
        [[nodiscard]] libcore::GetDefaultInterfaceResponse GetDefaultInterface(bool *rpcOK) const;

        // Idempotent snapshot of every running auto-selector group: it clears no
        // core-side counters, so polling it alongside QueryStats is safe.
        [[nodiscard]] libcore::QueryAutoSelectorsResponse QueryAutoSelectors(bool *rpcOK) const;

        // action: "recheck" forces a full sweep now, "select" pins the group to
        // member. An empty tag targets every auto-selector group.
        QString AutoSelectorAction(bool *rpcOK, const QString &tag, const QString &action,
                                   const QString &member = {}) const;

        // v2: hot swap (docs/superpowers/specs/2026-09-14-hot-swap-design.md, 3.3)
        //
        // Creates the outbounds/endpoints of a new generation inside the running
        // sing-box and retargets the stable slots at them, without closing the
        // instance. `appliedMs` (optional) receives how long the core took.
        //
        // Waits up to 30 s: `Create` starts each outbound synchronously and
        // wireguard/tailscale can take seconds. An empty return with *rpcOK true
        // means the swap succeeded.
        QString SwapOutbounds(bool *rpcOK, const libcore::SwapOutboundsReq &request, int *appliedMs = nullptr);

        // v2: hot swap, phase B (3.6). Replaces route.rules / dns.rules in place.
        // Either argument may be empty to leave that list alone. Cores without
        // phase B answer with an error string; the caller falls back to a full
        // restart.
        QString ReplaceRules(bool *rpcOK, const QString &routeRulesJson, const QString &dnsRulesJson);

        // Session checks: the live cookies of PHANTOM's browser (DevTools on
        // 127.0.0.1:port), or, with closeBrowser, asks that browser to exit.
        libcore::BrowserCookiesResp BrowserCookies(bool *rpcOK, int port, const QString &url, bool closeBrowser = false,
                                                   bool minimizeWindow = false);

    private:
        class LocalSocketChannel;
        std::unique_ptr<LocalSocketChannel> channel;
    };

    inline Client *defaultClient;
} // namespace API
