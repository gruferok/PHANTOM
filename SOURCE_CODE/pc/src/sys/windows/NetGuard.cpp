// v2: hot swap — Windows WFP kill switch held by the GUI process.
// docs/superpowers/specs/2026-09-14-hot-swap-design.md, 3.5.
//
// NEVER run this on a machine whose live VPN matters: while held, everything
// except PhantomCore.exe and loopback is blocked from connecting out.

#include "include/sys/NetGuard.h"

#ifdef Q_OS_WIN

// winsock2 must come before windows.h, and fwpmu.h after both.
#include <winsock2.h>
#include <ws2ipdef.h>
#include <windows.h>
#include <fwpmu.h>
#include <rpc.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QTimer>
#include <QUuid>
#include <mutex>

#include "include/global/Configs.hpp"
#include "include/global/Logger.hpp"
#include "include/global/Utils.hpp"
#include "include/database/SettingsRepo.h"

namespace Configs_sys::NetGuard {

    namespace {
        // Our own sublayer, so the filters below are weighed against each other
        // and not against sing-tun's (which lives in its own sublayer). The key is
        // generated per hold, as sing-tun generates its own: a fixed GUID would
        // make a second PHANTOM instance (-appdata) holding at the same time fail
        // with FWP_E_ALREADY_EXISTS and leave its restart gap open.
        GUID g_subLayerKey = {};

        constexpr UINT8 kWeightPermitCore = 13;
        constexpr UINT8 kWeightPermitLoopback = 12;
        constexpr UINT8 kWeightBlockAll = 11;

        std::mutex g_mu;               // guards everything below
        HANDLE g_engine = nullptr;     // non-null exactly while held
        bool g_held = false;
        qint64 g_heldAtMs = 0;
        quint64 g_holdSeq = 0;         // invalidates a safety timer of an older hold

        void log(const QString &line) {
            // Both the log window and throne-events.log (Logger's needles carry
            // "[guard]"), so an incident can be reconstructed days later.
            if (MW_show_log) MW_show_log(line);
            else LOG_INFO(line);
        }

        struct FilterSpec {
            const GUID *layer;
            FWP_ACTION_TYPE action;
            UINT8 weight;
            const wchar_t *name;
            FWPM_FILTER_CONDITION0 *conditions;
            UINT32 conditionCount;
        };

        bool addFilter(HANDLE engine, const FilterSpec &spec) {
            FWPM_FILTER0 filter = {};
            filter.layerKey = *spec.layer;
            filter.subLayerKey = g_subLayerKey;
            filter.displayData.name = const_cast<wchar_t *>(spec.name);
            filter.action.type = spec.action;
            filter.weight.type = FWP_UINT8;
            filter.weight.uint8 = spec.weight;
            filter.numFilterConditions = spec.conditionCount;
            filter.filterCondition = spec.conditions;
            const DWORD err = FwpmFilterAdd0(engine, &filter, nullptr, nullptr);
            if (err != ERROR_SUCCESS) {
                log(QString("[guard] failed to add filter %1: 0x%2")
                        .arg(QString::fromWCharArray(spec.name))
                        .arg(static_cast<quint32>(err), 0, 16));
                return false;
            }
            return true;
        }

        // Opens a dynamic session and installs the three filters on both ALE
        // connect layers. Everything is torn down by closing the engine handle,
        // so a failure part-way leaves nothing behind.
        bool engage() {
            FWPM_SESSION0 session = {};
            session.flags = FWPM_SESSION_FLAG_DYNAMIC;
            session.displayData.name = const_cast<wchar_t *>(L"PHANTOM traffic hold");
            session.displayData.description = const_cast<wchar_t *>(L"Blocks non-core egress while the core restarts");

            HANDLE engine = nullptr;
            DWORD err = FwpmEngineOpen0(nullptr, RPC_C_AUTHN_DEFAULT, nullptr, &session, &engine);
            if (err != ERROR_SUCCESS) {
                log(QString("[guard] cannot open WFP engine: 0x%1").arg(static_cast<quint32>(err), 0, 16));
                return false;
            }

            FWP_BYTE_BLOB *coreAppId = nullptr;
            const QString corePath = Configs::FindCoreRealPath();
            err = FwpmGetAppIdFromFileName0(reinterpret_cast<PCWSTR>(corePath.utf16()), &coreAppId);
            if (err != ERROR_SUCCESS || coreAppId == nullptr) {
                log(QString("[guard] cannot resolve app id of %1: 0x%2").arg(corePath).arg(static_cast<quint32>(err), 0, 16));
                FwpmEngineClose0(engine);
                return false;
            }

            auto fail = [&](const char *what) {
                log(QString("[guard] %1 failed, traffic NOT held").arg(what));
                FwpmFreeMemory0(reinterpret_cast<void **>(&coreAppId));
                FwpmEngineClose0(engine);
                return false;
            };

            err = FwpmTransactionBegin0(engine, 0);
            if (err != ERROR_SUCCESS) return fail("transaction begin");

            // A fresh key for this hold (QUuid converts to a GUID on Windows).
            g_subLayerKey = QUuid::createUuid();
            FWPM_SUBLAYER0 sublayer = {};
            sublayer.subLayerKey = g_subLayerKey;
            sublayer.displayData.name = const_cast<wchar_t *>(L"PHANTOM traffic hold");
            sublayer.weight = 0xFFFF; // above sing-tun's, so our block wins
            err = FwpmSubLayerAdd0(engine, &sublayer, nullptr);
            if (err != ERROR_SUCCESS) {
                FwpmTransactionAbort0(engine);
                return fail("sublayer add");
            }

            FWPM_FILTER_CONDITION0 coreCond = {};
            coreCond.fieldKey = FWPM_CONDITION_ALE_APP_ID;
            coreCond.matchType = FWP_MATCH_EQUAL;
            coreCond.conditionValue.type = FWP_BYTE_BLOB_TYPE;
            coreCond.conditionValue.byteBlob = coreAppId;

            FWP_V4_ADDR_AND_MASK loopback4 = {0x7f000000, 0xff000000}; // 127.0.0.0/8
            FWPM_FILTER_CONDITION0 loopback4Cond = {};
            loopback4Cond.fieldKey = FWPM_CONDITION_IP_REMOTE_ADDRESS;
            loopback4Cond.matchType = FWP_MATCH_EQUAL;
            loopback4Cond.conditionValue.type = FWP_V4_ADDR_MASK;
            loopback4Cond.conditionValue.v4AddrMask = &loopback4;

            FWP_V6_ADDR_AND_MASK loopback6 = {};
            loopback6.addr[15] = 1; // ::1
            loopback6.prefixLength = 128;
            FWPM_FILTER_CONDITION0 loopback6Cond = {};
            loopback6Cond.fieldKey = FWPM_CONDITION_IP_REMOTE_ADDRESS;
            loopback6Cond.matchType = FWP_MATCH_EQUAL;
            loopback6Cond.conditionValue.type = FWP_V6_ADDR_MASK;
            loopback6Cond.conditionValue.v6AddrMask = &loopback6;

            // Loopback by the stack's own flag as well as by address: a local
            // application talking to this machine through its LAN address (the
            // mixed inbound bound on 0.0.0.0, reached as 192.168.x.x) is loopback
            // to the stack but not to the address filters above. The same
            // condition WireGuard's Windows kill switch permits loopback with.
            FWPM_FILTER_CONDITION0 loopbackFlagCond = {};
            loopbackFlagCond.fieldKey = FWPM_CONDITION_FLAGS;
            loopbackFlagCond.matchType = FWP_MATCH_FLAGS_ALL_SET;
            loopbackFlagCond.conditionValue.type = FWP_UINT32;
            loopbackFlagCond.conditionValue.uint32 = FWP_CONDITION_FLAG_IS_LOOPBACK;

            const FilterSpec specs[] = {
                {&FWPM_LAYER_ALE_AUTH_CONNECT_V4, FWP_ACTION_PERMIT, kWeightPermitCore,
                 L"PHANTOM hold: permit core (v4)", &coreCond, 1},
                {&FWPM_LAYER_ALE_AUTH_CONNECT_V6, FWP_ACTION_PERMIT, kWeightPermitCore,
                 L"PHANTOM hold: permit core (v6)", &coreCond, 1},
                {&FWPM_LAYER_ALE_AUTH_CONNECT_V4, FWP_ACTION_PERMIT, kWeightPermitLoopback,
                 L"PHANTOM hold: permit loopback (v4)", &loopback4Cond, 1},
                {&FWPM_LAYER_ALE_AUTH_CONNECT_V6, FWP_ACTION_PERMIT, kWeightPermitLoopback,
                 L"PHANTOM hold: permit loopback (v6)", &loopback6Cond, 1},
                {&FWPM_LAYER_ALE_AUTH_CONNECT_V4, FWP_ACTION_PERMIT, kWeightPermitLoopback,
                 L"PHANTOM hold: permit loopback flag (v4)", &loopbackFlagCond, 1},
                {&FWPM_LAYER_ALE_AUTH_CONNECT_V6, FWP_ACTION_PERMIT, kWeightPermitLoopback,
                 L"PHANTOM hold: permit loopback flag (v6)", &loopbackFlagCond, 1},
                {&FWPM_LAYER_ALE_AUTH_CONNECT_V4, FWP_ACTION_BLOCK, kWeightBlockAll,
                 L"PHANTOM hold: block all (v4)", nullptr, 0},
                {&FWPM_LAYER_ALE_AUTH_CONNECT_V6, FWP_ACTION_BLOCK, kWeightBlockAll,
                 L"PHANTOM hold: block all (v6)", nullptr, 0},
            };
            for (const auto &spec : specs) {
                if (!addFilter(engine, spec)) {
                    FwpmTransactionAbort0(engine);
                    return fail("filter add");
                }
            }

            err = FwpmTransactionCommit0(engine);
            if (err != ERROR_SUCCESS) {
                FwpmTransactionAbort0(engine);
                return fail("transaction commit");
            }

            FwpmFreeMemory0(reinterpret_cast<void **>(&coreAppId));
            g_engine = engine;
            return true;
        }

        // Closing a dynamic session's engine handle removes its sublayer and
        // every filter in it — no per-filter bookkeeping to get wrong.
        void disengage() {
            if (g_engine == nullptr) return;
            FwpmEngineClose0(g_engine);
            g_engine = nullptr;
        }

        // Assumes g_mu is held.
        void releaseLocked(const QString &reason, bool byTimeout) {
            if (!g_held) return;
            const qint64 heldMs = QDateTime::currentMSecsSinceEpoch() - g_heldAtMs;
            disengage();
            g_held = false;
            g_holdSeq++;
            if (byTimeout) {
                log(QString("[guard] released by timeout after %1 s").arg(heldMs / 1000));
            } else {
                log(QString("[guard] released after %1 ms (%2)").arg(heldMs).arg(reason));
            }
        }

        // The design calls this timer the safety catch: it must not be possible to
        // remove it by mistake. The dialog does not go below 5 s; a value that
        // still reaches here as 0 (an older row, a hand-edited one) means the
        // default, not "never".
        constexpr int kDefaultHoldTimeoutSec = 60;

        void armSafetyTimer(quint64 seq, int seconds) {
            if (seconds <= 0) seconds = kDefaultHoldTimeoutSec;
            // The timer must live on the UI thread: Hold is also called from the
            // worker thread that runs a restart, and that thread dies with it.
            runOnUiThread([seq, seconds] {
                auto *t = new QTimer(qApp);
                t->setSingleShot(true);
                QObject::connect(t, &QTimer::timeout, t, [seq, t] {
                    t->deleteLater();
                    std::lock_guard<std::mutex> lock(g_mu);
                    if (!g_held || g_holdSeq != seq) return; // a newer hold, or already released
                    releaseLocked({}, true);
                });
                t->start(seconds * 1000);
            });
        }
    } // namespace

    bool Enabled() {
        if (Configs::dataManager == nullptr) return false;
        const auto &settings = Configs::dataManager->settingsRepo;
        if (settings == nullptr) return false;
        return settings->spmode_vpn && settings->vpn_strict_route;
    }

    bool IsHeld() {
        std::lock_guard<std::mutex> lock(g_mu);
        return g_held;
    }

    bool Hold(const QString &reason) {
        // A disabled hold is a user choice, not a failure: the restart may
        // proceed (and IsHeld() stays false for it).
        if (!Enabled()) return true;
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_held) return true;
        // V2-301: the caller must see that the block did NOT engage, or a
        // restart would open a direct-traffic window while the GUI believes
        // the machine is held.
        if (!engage()) return false;
        g_held = true;
        g_heldAtMs = QDateTime::currentMSecsSinceEpoch();
        const quint64 seq = ++g_holdSeq;
        log(QString("[guard] traffic held (%1)").arg(reason));
        armSafetyTimer(seq, Configs::dataManager->settingsRepo->guard_hold_timeout_sec);
        return true;
    }

    void Release(const QString &reason) {
        std::lock_guard<std::mutex> lock(g_mu);
        releaseLocked(reason, false);
    }

} // namespace Configs_sys::NetGuard

#endif // Q_OS_WIN
