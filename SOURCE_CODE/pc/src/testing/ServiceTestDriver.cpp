#include "include/testing/ServiceTestDriver.h"

#include "include/testing/BrowserSession.h"

#include "include/api/RPC.h"
#include "include/configs/generate.h"
#include "include/database/ProfilesRepo.h"
#include "include/database/entities/ServiceCheck.h"
#include "include/global/Configs.hpp"
#include "include/global/Utils.hpp"

#include <QThread>

using namespace API;

namespace Configs {
    namespace {
        // One core instance per batch, so this bounds config size rather than
        // concurrency - the same reasoning as TestRunner's batching.
        constexpr int kBatchSize = 100;

        using Outcome = ServiceTestDriver::Outcome;

        // Nothing was learned about this profile, and the reason is on our side.
        // Distinct from Unreachable, which is a statement about the server.
        Outcome noVerdict(const QString& why) {
            return Outcome{Verdict::Unknown, {}, 0, 0, why};
        }

        void fillRequestFromCheck(libcore::ServiceTestRequest& req, const ServiceCheck& check) {
            req.check_name = check.name.toStdString();
            req.url = check.url.toStdString();
            req.method = (check.method.isEmpty() ? QStringLiteral("GET") : check.method).toStdString();
            req.default_verdict = check.default_verdict.toStdString();
            req.test_timeout_ms = check.timeout_ms;
            req.body = check.body.toStdString();

            // Resolved rather than raw: a check with a session signs each
            // request, and the signature is only valid around the moment it is
            // made.
            for (const auto& [name, value] : check.ResolvedHeaders()) {
                // A header the user left blank is one they have not filled in
                // yet, not one they want sent empty. Sending it anyway makes the
                // request look deliberately malformed to the service, which
                // answers something other than the plain "no credentials" the
                // check's rules are written against.
                if (value.isEmpty()) continue;
                req.headers.push_back(QStringLiteral("%1: %2").arg(name, value).toStdString());
            }
            for (const auto& rule : check.rules) {
                libcore::ServiceRule wire;
                wire.match = rule.match.toStdString();
                wire.value = rule.value.toStdString();
                wire.header = rule.header.toStdString();
                wire.verdict = rule.verdict.toStdString();
                req.rules.push_back(wire);
            }
        }

        Outcome outcomeFrom(const libcore::ServiceTestRes& res) {
            Outcome outcome;
            outcome.verdict = QString::fromStdString(res.verdict.value());
            outcome.matchedRule = QString::fromStdString(res.matched_rule.value());
            outcome.status = res.status.value();
            outcome.latencyMs = res.latency_ms.value();
            outcome.error = QString::fromStdString(res.error.value());
            if (outcome.verdict.isEmpty()) outcome.verdict = Verdict::Unreachable;
            return outcome;
        }

        // Tests one slice of profiles through a single core instance.
        //
        // A slice whose config will not build is halved and each half retried.
        // Before that, one profile the generator choked on took the ninety-nine
        // that happened to share its batch down with it, and with "reject
        // unreachable" enabled those ninety-nine went to quarantine as though
        // they had failed a probe they were never actually given.
        // v2: `record` replaces the results hash this used to write into. One place
        // that decides a profile is answered for is also the only place that can
        // report it onwards exactly once, and the recursion below would otherwise
        // have had to be trusted not to answer twice.
        using Record = std::function<void(int profileID, const Outcome& outcome)>;

        void waitIfPaused(const std::function<bool()>& pauseRequested,
                          const std::function<bool()>& stopRequested) {
            while (pauseRequested && pauseRequested() && (!stopRequested || !stopRequested())) {
                QThread::msleep(100);
            }
        }

        void runSlice(const QList<int>& sliceIDs, const ServiceCheck& check, int concurrency,
                      const std::function<bool()>& stopRequested,
                      const std::function<bool()>& pauseRequested, const Record& record) {
            if (sliceIDs.isEmpty()) return;
            if (stopRequested && stopRequested()) return;

            auto profiles = dataManager->profilesRepo->GetProfileBatch(sliceIDs);
            auto build = BuildTestConfig(profiles);
            if (!build->error.isEmpty()) {
                if (sliceIDs.size() > 1) {
                    const int half = sliceIDs.size() / 2;
                    runSlice(sliceIDs.mid(0, half), check, concurrency, stopRequested, pauseRequested, record);
                    runSlice(sliceIDs.mid(half), check, concurrency, stopRequested, pauseRequested, record);
                    return;
                }
                // Down to a single profile and still failing. Whether the fault
                // is this profile or something global - a setting the core
                // cannot parse fails every config alike, which is how one sweep
                // once condemned an entire pool in under a second - the check
                // never ran, so it proved nothing. Reachability is the ping
                // stage's job, and that stage runs first.
                record(sliceIDs.first(), noVerdict(build->error));
                return;
            }

            // Profiles that need a core instance of their own, one request each.
            for (auto it = build->fullConfigs.constBegin(); it != build->fullConfigs.constEnd(); ++it) {
                waitIfPaused(pauseRequested, stopRequested);
                if (stopRequested && stopRequested()) break;
                libcore::ServiceTestRequest req;
                fillRequestFromCheck(req, check);
                req.config = it.value().toStdString();
                req.use_default_outbound = true;
                req.max_concurrency = concurrency;

                bool rpcOK = false;
                const auto resp = defaultClient->ServiceTest(&rpcOK, req);
                if (!rpcOK || resp.results.empty()) {
                    record(it.key(), noVerdict(QObject::tr("the core did not answer")));
                    continue;
                }
                record(it.key(), outcomeFrom(resp.results.front()));
            }

            if (build->outboundTags.empty()) return;
            if (stopRequested && stopRequested()) return;

            libcore::ServiceTestRequest req;
            fillRequestFromCheck(req, check);
            req.config = QJsonObject2QString(build->coreConfig, false).toStdString();
            req.xray_config = build->isXrayNeeded ? QJsonObject2QString(build->xrayConfig, false).toStdString() : "";
            req.need_xray = build->isXrayNeeded;
            req.max_concurrency = concurrency;
            for (const auto& tag : build->outboundTags) req.outbound_tags.push_back(tag.toStdString());
            for (const auto& full : build->xrayFullConfigs) req.xray_full_configs.push_back(full.toStdString());

            bool rpcOK = false;
            const auto resp = defaultClient->ServiceTest(&rpcOK, req);
            if (!rpcOK) {
                // The core failing to answer says nothing about any of these
                // servers, so none of them may be judged on it.
                for (const int id : sliceIDs) {
                    record(id, noVerdict(QObject::tr("the core did not answer")));
                }
                return;
            }

            for (const auto& res : resp.results) {
                const int entID = build->tag2entID.value(QString::fromStdString(res.outbound_tag.value()), -1);
                if (entID == -1) continue;
                record(entID, outcomeFrom(res));
            }
        }
    } // namespace

    QHash<int, ServiceTestDriver::Outcome> ServiceTestDriver::Run(const QList<int>& profileIDs,
                                                                  const ServiceCheck& check,
                                                                  int concurrency,
                                                                  const std::function<bool()>& stopRequested,
                                                                  const std::function<void(int, int)>& onProgress,
                                                                  const std::function<void(int, const Outcome&)>&
                                                                      onResult,
                                                                  const std::function<bool()>& pauseRequested) {
        QHash<int, Outcome> results;
        if (profileIDs.isEmpty()) return results;

        // v2: the one place a profile becomes "answered for". First answer wins,
        // and the caller hears about it once.
        const Record record = [&](const int profileID, const Outcome& outcome) {
            if (results.contains(profileID)) return;
            results.insert(profileID, outcome);
            if (onResult) onResult(profileID, outcome);
        };
        // Not an early empty return: the contract is that every profile comes
        // back with a verdict, and a caller reading a missing entry gets a
        // default-constructed Outcome whose verdict matches none of the branches
        // it tests - so every profile would slip through unjudged and unnoticed.
        if (check.url.isEmpty()) {
            for (const int id : profileIDs) {
                record(id, noVerdict(QObject::tr("the check has no URL")));
            }
            return results;
        }

        // A session taken from PHANTOM's browser is re-read before every batch:
        // a sweep of thousands outlives the cookies it started with.
        ServiceCheck working = check;
        for (int offset = 0; offset < profileIDs.size(); offset += kBatchSize) {
            waitIfPaused(pauseRequested, stopRequested);
            if (stopRequested && stopRequested()) break;
            if (offset > 0) BrowserSession::RefreshCookies(working);
            runSlice(profileIDs.mid(offset, kBatchSize), working, concurrency, stopRequested, pauseRequested, record);
            // After the slice rather than inside it: one core instance answers for
            // the whole batch, so there is no finer moment to report.
            if (onProgress) onProgress(qMin(offset + kBatchSize, profileIDs.size()), profileIDs.size());
        }

        // Anything left over is a profile this run never managed to ask about -
        // a cancelled sweep, most often. Reporting that as Unreachable would be
        // reporting a verdict nobody reached.
        for (const int id : profileIDs) {
            record(id, noVerdict(QObject::tr("no result")));
        }
        return results;
    }
} // namespace Configs
