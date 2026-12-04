import type { RuleAuditReport } from '../engine/rulesAndPorts';
import type {
  AuditFinding,
  EngineSettings,
  OriginType,
  PersistedState,
  PoolSource,
  ProtocolType,
  RouteProfile,
  ScheduleJob,
  TestRunMode,
} from '../engine/types';

export interface ControlStateResponse {
  state: PersistedState;
  ruleAudit: RuleAuditReport;
  auditFindings: AuditFinding[];
}

export interface ImportProfilesResponse extends ControlStateResponse {
  importSummary: {
    addedCount: number;
    skippedDuplicates: number;
    invalidCount: number;
    invalidLines: Array<{ lineNumber: number; line: string; reason: string }>;
  };
}

async function requestJson<T>(url: string, init?: RequestInit): Promise<T> {
  const res = await fetch(url, {
    headers: { 'Content-Type': 'application/json' },
    ...init,
  });
  const data = await res.json();
  if (!res.ok) {
    throw new Error((data && data.error) || `HTTP ${res.status}`);
  }
  return data as T;
}

export const api = {
  getState: () => requestJson<ControlStateResponse>('/api/state'),
  addProfile: (payload: {
    name: string;
    protocol: ProtocolType;
    host: string;
    port: number;
    country: string;
    groupId?: string;
    groupName?: string;
    sourceName?: string;
    originType?: OriginType;
  }) =>
    requestJson<ControlStateResponse>('/api/profiles', {
      method: 'POST',
      body: JSON.stringify(payload),
    }),
  importProfiles: (payload: {
    rawText: string;
    groupId?: string;
    groupName?: string;
    sourceName?: string;
  }) =>
    requestJson<ImportProfilesResponse>('/api/profiles/import', {
      method: 'POST',
      body: JSON.stringify(payload),
    }),
  batchProfiles: (payload: {
    ids: string[];
    action: 'delete' | 'move_group';
    groupId?: string;
    groupName?: string;
  }) =>
    requestJson<ControlStateResponse>('/api/profiles/batch', {
      method: 'POST',
      body: JSON.stringify(payload),
    }),
  deleteProfile: (id: string) =>
    requestJson<ControlStateResponse>(`/api/profiles/${encodeURIComponent(id)}`, {
      method: 'DELETE',
    }),
  resetMarkers: (targetIds?: string[]) =>
    requestJson<ControlStateResponse>('/api/profiles/reset-markers', {
      method: 'POST',
      body: JSON.stringify({ targetIds }),
    }),
  updateSettings: (patch: Partial<EngineSettings>) =>
    requestJson<ControlStateResponse>('/api/settings', {
      method: 'PATCH',
      body: JSON.stringify(patch),
    }),
  setConcurrency: (concurrency: number) =>
    requestJson<ControlStateResponse>('/api/runner/concurrency', {
      method: 'POST',
      body: JSON.stringify({ concurrency }),
    }),
  startRunner: (
    mode: TestRunMode,
    targetIds?: string[],
    thresholds?: { maxLatencyMs: number; minDownloadMbps: number; minUploadMbps: number },
  ) =>
    requestJson<ControlStateResponse>('/api/runner/start', {
      method: 'POST',
      body: JSON.stringify({ mode, targetIds, thresholds }),
    }),
  pauseRunner: () =>
    requestJson<ControlStateResponse>('/api/runner/pause', { method: 'POST' }),
  resumeRunner: () =>
    requestJson<ControlStateResponse>('/api/runner/resume', { method: 'POST' }),
  abortRunner: () =>
    requestJson<ControlStateResponse>('/api/runner/abort', { method: 'POST' }),
  clearCheckpoint: () =>
    requestJson<ControlStateResponse>('/api/runner/clear-checkpoint', { method: 'POST' }),
  addPoolSource: (payload: { name: string; url: string }) =>
    requestJson<ControlStateResponse>('/api/pool/sources', {
      method: 'POST',
      body: JSON.stringify(payload),
    }),
  updatePoolSource: (id: string, patch: Partial<PoolSource>) =>
    requestJson<ControlStateResponse>(`/api/pool/sources/${encodeURIComponent(id)}`, {
      method: 'PATCH',
      body: JSON.stringify(patch),
    }),
  deletePoolSource: (id: string) =>
    requestJson<ControlStateResponse>(`/api/pool/sources/${encodeURIComponent(id)}`, {
      method: 'DELETE',
    }),
  refreshPool: (options?: {
    sourceIds?: string[];
    runTestAfter?: boolean;
    mode?: TestRunMode;
    targetGroupId?: string;
  }) =>
    requestJson<ControlStateResponse>('/api/pool/refresh', {
      method: 'POST',
      body: JSON.stringify(options ?? {}),
    }),
  createScheduleJob: (payload: Partial<ScheduleJob>) =>
    requestJson<ControlStateResponse>('/api/scheduler/jobs', {
      method: 'POST',
      body: JSON.stringify(payload),
    }),
  updateScheduleJob: (id: string, patch: Partial<ScheduleJob>) =>
    requestJson<ControlStateResponse>(`/api/scheduler/jobs/${encodeURIComponent(id)}`, {
      method: 'PATCH',
      body: JSON.stringify(patch),
    }),
  deleteScheduleJob: (id: string) =>
    requestJson<ControlStateResponse>(`/api/scheduler/jobs/${encodeURIComponent(id)}`, {
      method: 'DELETE',
    }),
  runScheduleNow: (id: string) =>
    requestJson<ControlStateResponse>(`/api/scheduler/jobs/${encodeURIComponent(id)}/run`, {
      method: 'POST',
    }),
  simulateFault: () =>
    requestJson<ControlStateResponse>('/api/diagnostics/simulate-fault', { method: 'POST' }),
  remediateFault: () =>
    requestJson<ControlStateResponse>('/api/diagnostics/remediate', { method: 'POST' }),
  allocatePorts: (count = 3) =>
    requestJson<ControlStateResponse>('/api/diagnostics/allocate-ports', {
      method: 'POST',
      body: JSON.stringify({ count }),
    }),
  releaseLeases: () =>
    requestJson<ControlStateResponse>('/api/diagnostics/release-leases', { method: 'POST' }),
  saveRouteProfile: (id: string, payload: Partial<RouteProfile>) =>
    requestJson<ControlStateResponse>(`/api/route-profiles/${encodeURIComponent(id)}`, {
      method: 'PUT',
      body: JSON.stringify(payload),
    }),
  activateRouteProfile: (id: string) =>
    requestJson<ControlStateResponse>(`/api/route-profiles/${encodeURIComponent(id)}/activate`, {
      method: 'POST',
    }),
  deleteRouteProfile: (id: string) =>
    requestJson<ControlStateResponse>(`/api/route-profiles/${encodeURIComponent(id)}`, {
      method: 'DELETE',
    }),
  resetSeed: () =>
    requestJson<ControlStateResponse>('/api/state/reset-seed', { method: 'POST' }),
};
