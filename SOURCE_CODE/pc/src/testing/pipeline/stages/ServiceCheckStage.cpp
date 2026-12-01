#include "include/testing/pipeline/stages/ServiceCheckStage.h"

#include "include/database/ServiceChecksRepo.h"
#include "include/database/SettingsRepo.h"
#include "include/database/entities/ServiceCheck.h"
#include "include/global/Configs.hpp"
#include "include/testing/BrowserSession.h"
#include "include/testing/ServiceTestDriver.h"
#include "include/testing/pipeline/ServiceVerdictRule.h"

#include <QJsonArray>
#include <QStringList>
#include <QThread>

#include <functional>

namespace Configs {
    namespace {
        bool stopped(const StageContext& ctx) { return ctx.stopRequested && ctx.stopRequested(); }

        // What the run-stopping message says. Names the check, what the service
        // answered and what to do about it, because the person reading it has
        // to go and fix the check, not the servers.
        QString brokenCheckReason(const ServiceCheck& check, const int status, const QString& matchedRule,
                                  const QString& where, const QString& error = {}) {
            // A status of 0 with an error is a probe that never ran - the core
            // did not answer, the config would not build - and the error says
            // so more honestly than "no status" would.
            QString answer = status > 0 ? QObject::tr("HTTP %1").arg(status)
                                        : (error.isEmpty() ? QObject::tr("no status") : error);
            if (!matchedRule.isEmpty()) answer += QStringLiteral(", ") + matchedRule;
            QString hint;
            if ((status == 401 || status == 403) && check.browser_session) {
                hint = QObject::tr("the Google session from the PHANTOM browser was refused - sign in again "
                                   "with \"Open browser for login\" in Groups → Service checks");
            } else if (status == 401 || status == 403) {
                hint = check.auth_sapisid.isEmpty() && check.headers.isEmpty()
                           ? QObject::tr("the service wants credentials the check does not carry")
                           : QObject::tr("the session or key has expired - paste a fresh Cookie (and "
                                         "SAPISID) or key into the check in Groups → Service checks");
            } else if (status == 429) {
                hint = QObject::tr("the key's quota ran out - lower \"Probes at once\" or wait");
            } else {
                hint = QObject::tr("no rule of the check recognised the answer - look at its rules");
            }
            return QObject::tr("the check \"%1\" decided nothing %2 (%3): %4. The run was stopped "
                               "so that unverified servers are not passed as working.")
                .arg(check.name, where, answer, hint);
        }
    } // namespace

    QString ServiceCheckStage::displayName() const {
        return QObject::tr("Service checks");
    }

    StageResult ServiceCheckStage::run(const StageContext& ctx, const QList<int>& candidates) {
        StageResult result;

        QList<int> checkIDs;
        for (const auto entry : ctx.params["check_ids"].toArray()) checkIDs.append(entry.toInt(-1));
        if (checkIDs.isEmpty()) {
            // The stage is enabled but no service was picked, which decides
            // nothing about anyone. Rejecting here would be inventing a verdict.
            result.note = QObject::tr("the stage is enabled but no check is selected");
            if (ctx.log) ctx.log(QObject::tr("Service checks skipped: %1.").arg(result.note));
            result.keep = candidates;
            for (const int profileID : candidates) result.undecided.insert(profileID);
            return result;
        }

        // An unreachable service is ambiguous: the server may be fine and the
        // service merely down or slow. Off by default, because a false
        // rejection costs a working server.
        const bool rejectUnreachable = ctx.params["reject_unreachable"].toBool(false);

        // Zero, or absent in a plan written before this setting existed, means
        // the global figure. That number is sized for URL tests, which spread
        // themselves over as many different servers as there are probes; a
        // service check points every one of its requests at a single provider,
        // and one carrying an API key spends that key's quota doing it. Sixty-
        // four at a time against one endpoint is how a sweep turns into a wall
        // of rate-limit replies.
        const int planned = ctx.params["concurrency"].toInt(0);
        const int concurrency = planned > 0 ? planned : dataManager->settingsRepo->test_concurrent;

        QList<int> surviving = candidates;
        // Profiles the check could not be run against at all. They survive - a
        // question never asked is not an answer - but a run where this is large
        // is a run whose verdicts should not be trusted, and the report is the
        // only place that can say so.
        int notAsked = 0;
        // Profiles where the service answered and no rule recognised the answer.
        // Counted separately because it means something quite different: the
        // probe reached the service and still proved nothing, which is what a
        // check missing its credentials looks like from here. Silence on this
        // is how a check that approves everybody passes for a working one.
        int undecided = 0;
        // One line per check, so the report can be read as "this check passed N"
        // instead of only as a total that several checks contributed to.
        QStringList perCheck;
        // Checks the plan names that no longer exist.
        int missing = 0;
        for (int checkIdx = 0; checkIdx < checkIDs.size(); ++checkIdx) {
            const int checkID = checkIDs[checkIdx];
            const bool isLastCheck = (checkIdx + 1 == checkIDs.size());
            if (surviving.isEmpty()) break;
            while (ctx.pauseRequested && ctx.pauseRequested() && (!ctx.stopRequested || !ctx.stopRequested())) {
                QThread::msleep(100);
            }
            if (ctx.stopRequested && ctx.stopRequested()) {
                for (const int profileID : surviving) result.undecided.insert(profileID);
                break;
            }

            const auto stored = dataManager->serviceChecksRepo->GetCheck(checkID);
            if (stored == nullptr) {
                // A plan outliving the check it names. Counted rather than
                // skipped in silence: with every id stale the stage would keep
                // everyone and report a clean run, which is indistinguishable
                // from a stage that actually approved them.
                ++missing;
                for (const int profileID : surviving) result.undecided.insert(profileID);
                continue;
            }

            // A check that takes its session from PHANTOM's browser gets live
            // cookies here. This may wait for the user to sign in (Stop cancels
            // the wait); a session that stays dead stops the run, because every
            // probe would come back "no verdict" and pass everyone.
            const auto resolved = BrowserSession::Resolve(*stored, ctx.stopRequested);
            if (resolved.cancelled || stopped(ctx)) {
                result.keep = candidates;
                for (const int profileID : candidates) result.undecided.insert(profileID);
                return result;
            }
            if (!resolved.error.isEmpty()) {
                result.abortRun = QObject::tr("the check \"%1\" has no working Google session: %2. The run was "
                                              "stopped so that unverified servers are not passed as working.")
                                      .arg(stored->name, resolved.error);
                if (ctx.log) ctx.log(result.abortRun);
                result.keep = candidates;
                return result;
            }
            const auto check = resolved.check;

            // The pre-flight. One probe through the reference - the server known
            // to work - before spending a sweep on the whole group. If even that
            // answer decides nothing, the check itself is broken: an expired
            // session, a missing or exhausted key. Measured on 2026-09-23: an
            // AI Studio session cookie a month old answered 401
            // SESSION_COOKIE_INVALID through an allowed Finnish exit, so every
            // server came back "no verdict" and the stage passed the lot.
            if (ctx.referenceProfileID >= 0) {
                const auto preflight = ServiceTestDriver::Run({ctx.referenceProfileID}, *check, 1,
                                                              ctx.stopRequested)
                                           .value(ctx.referenceProfileID);
                if (preflight.verdict == Verdict::Unknown && preflight.error.isEmpty()) {
                    result.abortRun = brokenCheckReason(*check, preflight.status, preflight.matchedRule,
                                                        QObject::tr("even through the reference server"));
                    if (ctx.log) ctx.log(result.abortRun);
                    result.keep = candidates;
                    return result;
                }
            }

            if (ctx.log) {
                ctx.log(QObject::tr("Checking %1 on %2 profiles...").arg(check->name).arg(surviving.size()));
            }
            const int asked = surviving.size();
            // v2: reject timing "as soon as known". The driver answers per profile
            // as each batch lands, and the runner files what it is told while the
            // remaining batches are still being probed. The authoritative lists are
            // still built from the loop below, so the report and the counters are
            // the same whichever timing the plan uses.
            std::function<void(int, const ServiceTestDriver::Outcome&)> immediate;
            if (ctx.onRejected || ctx.onItemVerdict) {
                immediate = [onRejected = ctx.onRejected, onItemVerdict = ctx.onItemVerdict,
                             check, rejectUnreachable, isLastCheck](
                                const int profileID, const ServiceTestDriver::Outcome& outcome) {
                    if (outcome.verdict == Verdict::RegionBlocked) {
                        const QString reason = QObject::tr("%1: region not supported").arg(check->name);
                        if (onRejected) onRejected(profileID, reason);
                        if (onItemVerdict) onItemVerdict(profileID, false, reason);
                        return;
                    }
                    if (rejectUnreachable && outcome.verdict == Verdict::Unreachable) {
                        const QString reason = QObject::tr("%1: could not be reached").arg(check->name);
                        if (onRejected) onRejected(profileID, reason);
                        if (onItemVerdict) onItemVerdict(profileID, false, reason);
                        return;
                    }
                    if (isLastCheck && onItemVerdict &&
                        decideServiceOutcome(outcome.verdict.toStdString(), rejectUnreachable) ==
                            ServiceOutcomeDecision::KeepPassed) {
                        onItemVerdict(profileID, true, {});
                    }
                };
            }
            const auto outcomes = ServiceTestDriver::Run(surviving, *check, concurrency, ctx.stopRequested,
                                                         ctx.progress, immediate, ctx.pauseRequested);

            // Per check, because the stage runs several in sequence and one
            // summed row cannot answer the only question worth asking of it:
            // how many servers passed *this* check. A check with no credentials
            // sitting beside a working one is invisible in the total.
            int passed = 0;
            int blocked = 0;
            int unreachable = 0;
            int noVerdict = 0;
            // Answers that decided nothing, for this check alone - the figure
            // the broken-check guard reads. Both kinds count: a reply no rule
            // recognised, and a probe this side never managed to send.
            int undecidedHere = 0;
            // The most common status among them, so the report can say "401"
            // rather than only "something is wrong".
            QHash<int, int> undecidedStatuses;
            QString undecidedRule;
            // The first "never asked" error, so the report can say "the core
            // did not answer" rather than "no status".
            QString undecidedError;

            QList<int> stillGood;
            for (const int profileID : surviving) {
                if (!outcomes.contains(profileID)) {
                    ++notAsked;
                    result.undecided.insert(profileID);
                    stillGood.append(profileID);
                    continue;
                }
                const auto outcome = outcomes.value(profileID);

                // The survival semantics live in decideServiceOutcome (and its
                // test); this switch only translates a decision into counters,
                // reasons and report lines.
                switch (decideServiceOutcome(outcome.verdict.toStdString(), rejectUnreachable)) {
                    case ServiceOutcomeDecision::RejectRegionBlocked:
                        ++blocked;
                        result.Reject(profileID, QObject::tr("%1: region not supported").arg(check->name));
                        continue;
                    case ServiceOutcomeDecision::RejectUnreachable:
                        ++unreachable;
                        result.Reject(profileID, QObject::tr("%1: could not be reached").arg(check->name));
                        continue;
                    case ServiceOutcomeDecision::KeepUnreachableUndecided:
                        ++unreachable;
                        result.undecided.insert(profileID);
                        stillGood.append(profileID);
                        continue;
                    case ServiceOutcomeDecision::KeepPassed:
                        ++passed;
                        stillGood.append(profileID);
                        continue;
                    case ServiceOutcomeDecision::KeepUndecided:
                        break;
                }

                // Ok and Unknown both survive. A check that recognised nothing
                // has proved nothing, and proving nothing is not grounds to
                // throw a server away. That includes the driver's "could not
                // ask" outcomes (a config that would not build, a core that
                // did not answer): the error field says why nothing was asked
                // and is never evidence against the server.
                result.undecided.insert(profileID);
                ++noVerdict;
                ++undecided;
                // Guard input, whatever the status: an answer that decided
                // nothing counts against the check whether the service replied
                // with a page no rule matched (200, 401, 429, ...) or this
                // side never managed to ask at all (status 0, error says why).
                // The old `status == 200 || status == 0` filter never saw 4xx
                // because a blanket `status >= 400` reject used to drop those
                // profiles first - exactly the statuses brokenCheckReason()
                // carries hints for.
                ++undecidedHere;
                ++undecidedStatuses[outcome.status];
                if (undecidedRule.isEmpty()) undecidedRule = outcome.matchedRule;
                if (undecidedError.isEmpty() && outcome.status == 0) undecidedError = outcome.error;
                stillGood.append(profileID);
            }
            surviving = stillGood;

            perCheck << QObject::tr("%1: %2 asked · %3 ok · %4 region-blocked · %5 unreachable · "
                                    "%6 no verdict")
                            .arg(check->name)
                            .arg(asked)
                            .arg(passed)
                            .arg(blocked)
                            .arg(unreachable)
                            .arg(noVerdict);

            // The guard for a run without a reference, or a check that broke
            // halfway through: when most of the servers that were asked came
            // back with an answer that decided nothing, "the rest passed"
            // means nothing either. Stopping costs one more run after the
            // credentials are fixed; carrying on hands every unverified server
            // to the alive group as though AI Studio had approved it. Probes
            // this side never managed to send count as undecided here too: a
            // run that could not ask is not a run that verified anything.
            const int answered = asked - unreachable;
            if (!stopped(ctx) && undecidedHere > 0 && undecidedHere * 2 > answered) {
                int status = 0;
                int seen = 0;
                for (auto it = undecidedStatuses.constBegin(); it != undecidedStatuses.constEnd(); ++it) {
                    if (it.value() > seen) { seen = it.value(); status = it.key(); }
                }
                result.abortRun = brokenCheckReason(
                    *check, status, undecidedRule,
                    QObject::tr("for %1 of %2 servers").arg(undecidedHere).arg(answered),
                    undecidedError);
                perCheck << result.abortRun;
                result.note = perCheck.join(QStringLiteral("\n"));
                if (ctx.log) ctx.log(result.note);
                result.keep = candidates;
                result.reject.clear();
                result.reasons.clear();
                return result;
            }
        }

        QStringList notes = perCheck;
        if (missing > 0) {
            notes << QObject::tr("%1 selected check(s) no longer exist and were not run")
                         .arg(missing);
        }
        if (notAsked > 0) {
            notes << QObject::tr("%1 probe(s) could not be run at all (config or core trouble)").arg(notAsked);
        }
        if (undecided > 0) {
            notes << QObject::tr("%1 answer(s) decided nothing - a check that recognises nothing "
                                 "approves everyone, so look at its credentials and rules")
                         .arg(undecided);
        }
        if (!notes.isEmpty()) {
            // One line per check plus the warnings. The report shows the first
            // line in the cell and the whole thing on hover, which is what makes
            // a multi-check stage readable at all.
            result.note = notes.join(QStringLiteral("\n"));
            if (ctx.log) ctx.log(result.note);
        }

        result.keep = surviving;
        return result;
    }
} // namespace Configs
