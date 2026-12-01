#pragma once
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>

#include "include/database/entities/Profile.h"

namespace Configs
{
    class ExtraCoreData
    {
        public:
        QString path;
        QString args;
        QString config;
        bool noLog = false;
    };

    struct TrafficChainGroup {
        QString watchTag;
        QList<std::shared_ptr<Profile>> profiles;
    };

    struct AutoSelectorBuildInfo {
        QString groupTag;
        std::shared_ptr<Profile> profile;
        QList<QPair<QString, std::shared_ptr<Profile>>> members;
    };

    // v2: hot swap (docs/superpowers/specs/2026-09-14-hot-swap-design.md, 3.2)
    //
    // One slot and the generation-tagged outbound it must point at. Slots
    // (`proxy`, `warp-bypass`, `rslot-<k>`, `main-tail`, `rslot-<k>-tail`,
    // `pool-<n>-tail`) are created once when the core starts and live for the
    // whole session; everything they point at carries an `@<generation>` suffix
    // and is replaced wholesale by SwapOutbounds.
    struct SlotTargeting {
        QString slot;
        QString target;
    };

    // v2: hot swap — one Xray -> sing-box bridge inbound as the running build left
    // it. Both halves have to be carried forward: the listen port *and* the
    // credentials are part of the `inbounds` section, and a freshly randomised
    // password alone would make every generation's config look different and force
    // a full restart.
    struct StableBridge {
        int port = 0;
        QString auth;
    };

    // v2: hot swap — what the previous build of the *running* profile settled on
    // and the next build has to keep identical, or the `inbounds` / `route`
    // sections would differ and force a full restart.
    struct StableBuildState {
        // Chain key ("main", "rslot-<k>", "pool-<n>") -> its Xray -> sing-box bridge
        // inbound. Empty for the first build of a session.
        QMap<QString, StableBridge> xrayToSingBridges;
    };

    class BuildConfigResult {
    public:
        QString error;
        QJsonObject coreConfig;
        QString tunIPv4CIDR;
        bool isXrayNeeded = false;
        QJsonObject xrayConfig;
        // Opaque full configs, one instance each; never merged into xrayConfig.
        QStringList xrayFullConfigs;
        std::shared_ptr<ExtraCoreData> extraCoreData = std::make_shared<ExtraCoreData>();

        QList<TrafficChainGroup> chainGroups;
        QList<AutoSelectorBuildInfo> autoSelectors;

        // ---------------------------------------------- v2: hot swap (3.2/3.4)
        // Generation this config was built for; every non-slot outbound tag ends
        // in "@<generation>".
        int generation = 1;
        // A custom full config is handed to the core verbatim: no slots, no
        // generations, never swappable.
        bool customFullConfig = false;
        // The new generation's outbounds / endpoints as JSON, in creation order:
        // dependencies first, so nearest to the PC first and the exit last. These
        // are exactly the members of coreConfig["outbounds"] / ["endpoints"] that
        // carry a generation suffix - the slots and `direct` are not in here.
        QStringList genOutbounds;
        QStringList genEndpoints;
        // Where every slot must point once the above exist.
        QList<SlotTargeting> slotTargets;
        // Bridge inbounds this build used, to be fed back through StableBuildState.
        QMap<QString, StableBridge> xrayToSingBridges;
        // Server domains of this profile and of the route profile's outbounds. They
        // reach the core through the phantom-direct-domains rule-set file, not
        // through dns.rules - so whoever is about to hand this config to the core
        // writes them with WriteDirectDomainsRuleSet first.
        QStringList directDomains;
        // Tags (with their generation suffix) of the sing-box socks outbounds that
        // bridge into an Xray instance of this build: the sing-box -> Xray hop of a
        // chain, and the hop into a custom Xray full config. Their port and
        // credentials are fresh every build by design (the new Xray lives beside
        // the draining old one), so two builds of the same profile differ there
        // and nowhere else; MainWindow needs to know which outbounds to overlook
        // when deciding that a rebuild changed nothing.
        QStringList volatileBridgeTags;
        // Xray runtime fields forwarded via Start/SwapOutbounds rather than inside xrayConfig JSON.
        QString xrayOutboundDnsStrategy;
        bool xrayLazyStart = false;
        int xrayIdleSeconds = 0;
        int xrayFullIdleSeconds = 0;
    };

    class BuildTestConfigResult {
    public:
        QString error;
        QMap<int, QString> fullConfigs;
        QStringList xrayFullConfigs;
        QMap<QString, int> tag2entID;
        QJsonObject coreConfig;
        QJsonObject xrayConfig;
        bool isXrayNeeded = false;
        QStringList outboundTags;
    };

    inline QString get_jsdelivr_link(QString link)
    {
        if(Configs::dataManager->settingsRepo->ruleset_mirror == Mirrors::GITHUB)
            return link;
        if(auto url = QUrl(link); url.isValid() && url.host() == "raw.githubusercontent.com")
        {
            QStringList list = url.path().split('/');
            QString result;
            switch(Configs::dataManager->settingsRepo->ruleset_mirror) {
            case Mirrors::GCORE: result = "https://gcore.jsdelivr.net/gh"; break;
            case Mirrors::QUANTIL: result = "https://quantil.jsdelivr.net/gh"; break;
            case Mirrors::FASTLY: result = "https://fastly.jsdelivr.net/gh"; break;
            case Mirrors::CDN: result = "https://cdn.jsdelivr.net/gh"; break;
            default: result = "https://testingcf.jsdelivr.net/gh";
            }

            int index = 0;
            foreach(QString item, list)
            {
                if(!item.isEmpty())
                {
                    if(index == 2)
                        result += "@" + item;
                    else
                        result += "/" + item;
                    index++;
                }
            }
            return result;
        }
        return link;
    }

    constexpr int warpProfileID = -2408;

    // v2: hot swap — `generation` numbers the outbound tags this build creates
    // (>= 1, reset to 1 whenever the core starts); `stable` carries forward the
    // bridge ports of the running build so `inbounds` stays byte-identical
    // between generations. The defaults reproduce the pre-swap behaviour for
    // every caller that only wants a config (export, validation).
    std::shared_ptr<BuildConfigResult> BuildSingBoxConfig(const std::shared_ptr<Profile> &ent,
                                                          int generation = 1,
                                                          const StableBuildState &stable = {});

    // v2: hot swap — rewrites <config>/phantom-direct-domains.json, the local
    // rule-set the dns section points at, with the server domains of the profile
    // that is about to run. Called just before the config reaches the core (Start
    // or SwapOutbounds) and never for a config that is only being inspected: the
    // running instance re-reads the file on its own, so writing another profile's
    // domains would take the running one's out from under it.
    void WriteDirectDomainsRuleSet(const QStringList &domains);

    // v2: hot swap — substitutes each slot's target back into the places that
    // reference the slot and drops the slot outbounds, so an exported config runs
    // on a plain sing-box that has never heard of `phantom-slot`.
    QJsonObject FoldSlots(const QJsonObject &coreConfig);

    bool IsValid(const std::shared_ptr<Profile> &ent);

    // `chainHops` names hop lists for profiles that are not in the repository:
    // keyed by the id a synthetic chain profile carries, in Configs::chain order.
    // Only BuildChainTestConfig uses it; every other caller leaves it empty.
    std::shared_ptr<BuildTestConfigResult> BuildTestConfig(
        const QList<std::shared_ptr<Profile>> &profiles,
        const QHash<int, QList<int>> &chainHops = {});

    // v2: chain editor — a test build for a chain that has never been saved.
    //
    // The editor's "check" button has to probe the chain exactly as it stands in
    // the dialog, and every test path so far can only build from saved profiles:
    // BuildTestConfig resolves a chain through the repository by its id. Rather
    // than saving a throwaway row for every attempt (and deleting it again, which
    // races every list refresh), the hop list is handed over directly.
    //
    // `hopIDs` is in Configs::chain order — first hop from this PC first, exit
    // last, the same order the editor's list shows. The synthetic profile has no
    // group, so a group's landing/front proxies are deliberately not applied: what
    // is being checked is the chain the user is assembling, not the group it will
    // be dropped into.
    std::shared_ptr<BuildTestConfigResult> BuildChainTestConfig(const QList<int> &hopIDs);
}
