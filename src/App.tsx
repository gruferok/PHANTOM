import { useCallback, useEffect, useState } from 'react';
import { api, type ControlStateResponse } from './api/client';
import { AddressesMatrixView } from './components/AddressesMatrixView';
import { AuditReportView } from './components/AuditReportView';
import { RulesPortsView } from './components/RulesPortsView';
import { SchedulerPoolView } from './components/SchedulerPoolView';
import { TopNav, type WorkspaceTab } from './components/TopNav';
import type { ProtocolType, ScheduleJob, TestRunMode } from './engine/types';

export default function App() {
  const [activeTab, setActiveTab] = useState<WorkspaceTab>('addresses');
  const [data, setData] = useState<ControlStateResponse | null>(null);
  const [loading, setLoading] = useState(true);
  const [busy, setBusy] = useState(false);
  const [errorMsg, setErrorMsg] = useState<string | null>(null);

  const loadState = useCallback(async () => {
    try {
      const next = await api.getState();
      setData(next);
      setErrorMsg(null);
    } catch (err) {
      setErrorMsg(err instanceof Error ? err.message : 'Ошибка загрузки состояния сервера');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    loadState();
  }, [loadState]);

  const isRunning = data?.state.checkpoint?.status === 'running';

  useEffect(() => {
    const intervalMs = isRunning ? 280 : 3500;
    const timer = setInterval(() => {
      api
        .getState()
        .then((next) => setData(next))
        .catch(() => {
          // Keep current state on transient poll blip
        });
    }, intervalMs);
    return () => clearInterval(timer);
  }, [isRunning]);

  const runAction = async (fn: () => Promise<ControlStateResponse>) => {
    setBusy(true);
    setErrorMsg(null);
    try {
      const next = await fn();
      setData(next);
    } catch (err) {
      setErrorMsg(err instanceof Error ? err.message : 'Ошибка выполнения команды');
    } finally {
      setBusy(false);
    }
  };

  const checkpoint = data?.state.checkpoint ?? null;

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

  return (
    <div className="min-h-screen bg-slate-50 text-slate-900">
      <TopNav
        activeTab={activeTab}
        onSelectTab={setActiveTab}
        checkpoint={checkpoint}
        onPrimaryAction={handlePrimaryTopAction}
        busy={busy}
      />

      <main className="max-w-[1440px] mx-auto px-6 py-6 space-y-6">
        {errorMsg && (
          <div
            role="alert"
            className="px-4 py-3 rounded-lg bg-red-50 border border-red-200 text-sm text-red-800 flex items-center justify-between gap-4"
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
          <div className="bg-white border border-slate-200 rounded-xl p-8 space-y-4">
            <div className="h-6 w-64 bg-slate-100 rounded animate-pulse" />
            <div className="h-4 w-96 bg-slate-100 rounded animate-pulse" />
            <div className="h-48 w-full bg-slate-100 rounded animate-pulse" />
          </div>
        ) : (
          <>
            {activeTab === 'addresses' && (
              <AddressesMatrixView
                profiles={data.state.profiles}
                checkpoint={data.state.checkpoint}
                busy={busy}
                onStartRun={(mode: TestRunMode, targetIds?: string[]) =>
                  void runAction(() => api.startRunner(mode, targetIds))
                }
                onPauseRun={() => void runAction(() => api.pauseRunner())}
                onResumeRun={() => void runAction(() => api.resumeRunner())}
                onAbortRun={() => void runAction(() => api.abortRunner())}
                onClearCheckpoint={() => void runAction(() => api.clearCheckpoint())}
                onResetMarkers={(targetIds?: string[]) =>
                  void runAction(() => api.resetMarkers(targetIds))
                }
                onAddProfile={async (payload: {
                  name: string;
                  protocol: ProtocolType;
                  host: string;
                  port: number;
                  country: string;
                }) => {
                  await runAction(() => api.addProfile(payload));
                }}
                onDeleteProfile={(id: string) => void runAction(() => api.deleteProfile(id))}
              />
            )}

            {activeTab === 'scheduler' && (
              <SchedulerPoolView
                schedules={data.state.schedules}
                poolSources={data.state.poolSources}
                busy={busy}
                onRefreshPool={() => void runAction(() => api.refreshPool())}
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
                busy={busy}
                onSimulateFault={() => void runAction(() => api.simulateFault())}
                onRemediate={() => void runAction(() => api.remediateFault())}
                onAllocatePorts={() => void runAction(() => api.allocatePorts(3))}
                onReleaseLeases={() => void runAction(() => api.releaseLeases())}
              />
            )}

            {activeTab === 'audit' && (
              <AuditReportView findings={data.auditFindings} />
            )}
          </>
        )}
      </main>
    </div>
  );
}
