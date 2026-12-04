import { lazy, Suspense, useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { api, type ControlStateResponse } from './api/client';
import { AddressesMatrixView } from './components/AddressesMatrixView';
import { TopNav, type WorkspaceTab } from './components/TopNav';
import type { OriginType, ProtocolType, ScheduleJob, TestRunMode } from './engine/types';

const SchedulerPoolView = lazy(() =>
  import('./components/SchedulerPoolView').then((m) => ({ default: m.SchedulerPoolView })),
);
const RulesPortsView = lazy(() =>
  import('./components/RulesPortsView').then((m) => ({ default: m.RulesPortsView })),
);
const AuditReportView = lazy(() =>
  import('./components/AuditReportView').then((m) => ({ default: m.AuditReportView })),
);
const RouteProfileModal = lazy(() =>
  import('./components/RouteProfileModal').then((m) => ({ default: m.RouteProfileModal })),
);

export default function App() {
  const [activeTab, setActiveTab] = useState<WorkspaceTab>('addresses');
  const [data, setData] = useState<ControlStateResponse | null>(null);
  const [loading, setLoading] = useState(true);
  const [busy, setBusy] = useState(false);
  const [errorMsg, setErrorMsg] = useState<string | null>(null);
  const [routeModalOpen, setRouteModalOpen] = useState(false);

  const mutationGenRef = useRef(0);
  const inFlightActionsRef = useRef(0);

  const loadState = useCallback(async () => {
    const startGen = mutationGenRef.current;
    try {
      const next = await api.getState();
      if (mutationGenRef.current === startGen && inFlightActionsRef.current === 0) {
        setData(next);
      }
      setErrorMsg(null);
    } catch (err) {
      setErrorMsg(err instanceof Error ? err.message : 'Ошибка загрузки состояния сервера');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void loadState();
  }, [loadState]);

  const isRunning = data?.state.checkpoint?.status === 'running';

  useEffect(() => {
    let cancelled = false;
    let timer: ReturnType<typeof setTimeout> | null = null;
    const intervalMs = isRunning ? 260 : 3500;

    const tick = async () => {
      const startGen = mutationGenRef.current;
      if (inFlightActionsRef.current === 0) {
        try {
          const next = await api.getState();
          if (!cancelled && mutationGenRef.current === startGen && inFlightActionsRef.current === 0) {
            setData(next);
          }
        } catch {
          // Keep current state on transient poll blip
        }
      }
      if (!cancelled) {
        timer = setTimeout(() => void tick(), intervalMs);
      }
    };

    timer = setTimeout(() => void tick(), intervalMs);
    return () => {
      cancelled = true;
      if (timer) clearTimeout(timer);
    };
  }, [isRunning]);

  const runAction = async (fn: () => Promise<ControlStateResponse>, lockUi = true) => {
    mutationGenRef.current += 1;
    inFlightActionsRef.current += 1;
    if (lockUi) setBusy(true);
    setErrorMsg(null);
    try {
      const next = await fn();
      setData(next);
    } catch (err) {
      setErrorMsg(err instanceof Error ? err.message : 'Ошибка выполнения команды');
    } finally {
      inFlightActionsRef.current = Math.max(0, inFlightActionsRef.current - 1);
      if (lockUi) setBusy(false);
    }
  };

  const checkpoint = data?.state.checkpoint ?? null;
  const concurrency = data?.state.settings.concurrency ?? 4;
  const routeProfiles = data?.state.routeProfiles ?? [];
  const activeRouteProfileId = data?.state.activeRouteProfileId ?? 'route-default';
  const activeRouteProfileName =
    routeProfiles.find((rp) => rp.id === activeRouteProfileId)?.name ??
    routeProfiles[0]?.name ??
    'Default';

  const groups = useMemo(() => {
    const map = new Map<string, string>();
    for (const p of data?.state.profiles ?? []) {
      map.set(p.groupId, p.groupName);
    }
    return Array.from(map.entries()).map(([id, name]) => ({ id, name }));
  }, [data?.state.profiles]);

  const handlePrimaryTopAction = () => {
    if (checkpoint?.status === 'running') {
      void runAction(() => api.pauseRunner());
      return;
    }
    if (checkpoint?.status === 'paused') {
      void runAction(() => api.resumeRunner());
      return;
    }
    setActiveTab('addresses');
    void runAction(() => api.startRunner('pipeline'));
  };

  const tabFallback = (
    <div className="bg-white border border-slate-200 rounded-xl p-6 space-y-3">
      <div className="h-5 w-48 bg-slate-100 rounded animate-pulse" />
      <div className="h-32 w-full bg-slate-100 rounded animate-pulse" />
    </div>
  );

  return (
    <div className="min-h-screen bg-slate-50 text-slate-900">
      <TopNav
        activeTab={activeTab}
        onSelectTab={setActiveTab}
        checkpoint={checkpoint}
        concurrency={concurrency}
        activeRouteProfileName={activeRouteProfileName}
        onOpenRouteProfile={() => setRouteModalOpen(true)}
        onPrimaryAction={handlePrimaryTopAction}
        onAbortAction={() => void runAction(() => api.abortRunner())}
        busy={busy}
      />

      <main className="max-w-[1560px] mx-auto px-4 sm:px-6 py-4 space-y-3">
        {errorMsg && (
          <div
            role="alert"
            className="px-4 py-2.5 rounded-lg bg-red-50 border border-red-200 text-sm text-red-800 flex items-center justify-between gap-4"
          >
            <span>{errorMsg}</span>
            <button
              type="button"
              onClick={() => setErrorMsg(null)}
              className="text-xs font-medium underline underline-offset-2 shrink-0"
            >
              Скрыть
            </button>
          </div>
        )}

        {loading || !data ? (
          <div className="bg-white border border-slate-200 rounded-xl p-6 space-y-3">
            <div className="h-6 w-64 bg-slate-100 rounded animate-pulse" />
            <div className="h-4 w-96 bg-slate-100 rounded animate-pulse" />
            <div className="h-48 w-full bg-slate-100 rounded animate-pulse" />
          </div>
        ) : (
          <Suspense fallback={tabFallback}>
            {activeTab === 'addresses' && (
              <AddressesMatrixView
                profiles={data.state.profiles}
                checkpoint={data.state.checkpoint}
                settings={data.state.settings}
                busy={busy}
                onStartRun={(mode: TestRunMode, targetIds?: string[]) =>
                  void runAction(() => api.startRunner(mode, targetIds))
                }
                onPauseRun={() => void runAction(() => api.pauseRunner())}
                onResumeRun={() => void runAction(() => api.resumeRunner())}
                onAbortRun={() => void runAction(() => api.abortRunner())}
                onClearCheckpoint={() => void runAction(() => api.clearCheckpoint())}
                onSetConcurrency={(nextConcurrency: number) =>
                  void runAction(() => api.setConcurrency(nextConcurrency), false)
                }
                onSelectReferenceProfile={(profileId: string | null) =>
                  void runAction(() => api.updateSettings({ referenceProfileId: profileId }), false)
                }
                onResetMarkers={(targetIds?: string[]) =>
                  void runAction(() => api.resetMarkers(targetIds))
                }
                onAddProfile={async (payload: {
                  name: string;
                  protocol: ProtocolType;
                  host: string;
                  port: number;
                  country: string;
                  groupId?: string;
                  groupName?: string;
                  sourceName?: string;
                  originType?: OriginType;
                }) => {
                  await runAction(() => api.addProfile(payload));
                }}
                onImportProfiles={async (payload) => {
                  let summary: {
                    addedCount: number;
                    skippedDuplicates: number;
                    invalidCount: number;
                    invalidLines: Array<{ lineNumber: number; line: string; reason: string }>;
                  } | null = null;
                  await runAction(async () => {
                    const res = await api.importProfiles(payload);
                    summary = res.importSummary;
                    return res;
                  });
                  return summary;
                }}
                onBatchProfiles={async (payload) => {
                  await runAction(() => api.batchProfiles(payload));
                }}
                onUpdateThresholds={async (thresholds) => {
                  await runAction(() => api.updateSettings({ thresholds }), false);
                }}
                onDeleteProfile={(id: string) => void runAction(() => api.deleteProfile(id))}
              />
            )}

            {activeTab === 'scheduler' && (
              <SchedulerPoolView
                schedules={data.state.schedules}
                poolSources={data.state.poolSources}
                groups={groups}
                runnerActive={
                  data.state.checkpoint?.status === 'running' ||
                  data.state.checkpoint?.status === 'paused'
                }
                busy={busy}
                onRefreshPool={(sourceIds?: string[]) =>
                  void runAction(() => api.refreshPool({ sourceIds }))
                }
                onRefreshPoolAndTest={(targetGroupId: string, mode: TestRunMode) =>
                  void runAction(() =>
                    api.refreshPool({ runTestAfter: true, targetGroupId, mode }),
                  )
                }
                onTogglePoolSource={(id: string, enabled: boolean) =>
                  void runAction(() => api.updatePoolSource(id, { enabled }))
                }
                onDeletePoolSource={(id: string) =>
                  void runAction(() => api.deletePoolSource(id))
                }
                onAddPoolSource={async (payload) => {
                  await runAction(() => api.addPoolSource(payload));
                }}
                onCreateSchedule={async (payload: Partial<ScheduleJob>) => {
                  await runAction(() => api.createScheduleJob(payload));
                }}
                onToggleSchedule={(id: string, enabled: boolean) =>
                  void runAction(() => api.updateScheduleJob(id, { enabled }))
                }
                onRunScheduleNow={(id: string) =>
                  void runAction(() => api.runScheduleNow(id))
                }
                onDeleteSchedule={(id: string) =>
                  void runAction(() => api.deleteScheduleJob(id))
                }
              />
            )}

            {activeTab === 'rules' && (
              <RulesPortsView
                routingRules={data.state.routingRules}
                portLeases={data.state.portLeases}
                settings={data.state.settings}
                ruleAudit={data.ruleAudit}
                logs={data.state.logs}
                activeRouteProfileName={activeRouteProfileName}
                busy={busy}
                onOpenRouteProfile={() => setRouteModalOpen(true)}
                onSimulateFault={() => void runAction(() => api.simulateFault())}
                onRemediate={() => void runAction(() => api.remediateFault())}
                onAllocatePorts={() => void runAction(() => api.allocatePorts(3))}
                onReleaseLeases={() => void runAction(() => api.releaseLeases())}
              />
            )}

            {activeTab === 'audit' && (
              <AuditReportView findings={data.auditFindings} />
            )}
          </Suspense>
        )}
      </main>

      {data && routeModalOpen && (
        <Suspense fallback={null}>
          <RouteProfileModal
            open={routeModalOpen}
            routeProfiles={routeProfiles}
            activeRouteProfileId={activeRouteProfileId}
            serverProfiles={data.state.profiles}
            busy={busy}
            onClose={() => setRouteModalOpen(false)}
            onSave={async (id, payload) => {
              await runAction(() => api.saveRouteProfile(id, payload));
            }}
            onActivateProfile={async (id) => {
              await runAction(() => api.activateRouteProfile(id));
            }}
            onDeleteProfile={async (id) => {
              await runAction(() => api.deleteRouteProfile(id));
            }}
          />
        </Suspense>
      )}
    </div>
  );
}
