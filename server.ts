import fs from 'node:fs';
import path from 'node:path';
import express from 'express';
import { createServer as createViteServer } from 'vite';
import { createEmptyMarkers, resolveProfileOriginType } from './src/engine/markersFilterSort';
import { PHANTOM_AUDIT_FINDINGS } from './src/engine/phantomRepoFindings';
import {
  abortPipelineCheckpoint,
  clampConcurrency,
  computeCheckpointProgress,
  createPipelineCheckpoint,
  DEFAULT_THRESHOLDS,
  pausePipelineCheckpoint,
  resumePipelineCheckpoint,
  stepPipelineBatch,
  updateCheckpointConcurrency,
} from './src/engine/pipelineRunner';
import {
  allocateUniquePorts,
  diagnoseRulesAndPorts,
  releasePortsByOwner,
  remediateRulesAndPorts,
  simulateLegacyFault,
} from './src/engine/rulesAndPorts';
import {
  computeNextDueAt,
  evaluateSchedules,
  markScheduleCompleted,
} from './src/engine/scheduler';
import { createInitialSeedState } from './src/engine/seedData';
import { parseShareLinks } from './src/engine/shareLinks';
import type {
  DiagnosticLogEntry,
  OriginType,
  PersistedState,
  PipelineCheckpoint,
  PoolSource,
  ProfileAddress,
  ProtocolType,
  RouteProfile,
  RouteProfileRule,
  ScheduleJob,
  TestRunMode,
} from './src/engine/types';

const PORT = Number(process.env.PORT ?? 3000);
const DATA_DIR = path.resolve(process.cwd(), '.phantom-data');
const STATE_FILE = path.join(DATA_DIR, 'state.json');

function ensureDataDir(): void {
  if (!fs.existsSync(DATA_DIR)) {
    fs.mkdirSync(DATA_DIR, { recursive: true });
  }
}

function appendLog(
  state: PersistedState,
  level: DiagnosticLogEntry['level'],
  subsystem: DiagnosticLogEntry['subsystem'],
  message: string,
): void {
  const entry: DiagnosticLogEntry = {
    id: `log-${Date.now()}-${Math.random().toString(36).slice(2, 7)}`,
    timestamp: new Date().toISOString(),
    level,
    subsystem,
    message,
  };
  state.logs = [entry, ...state.logs].slice(0, 120);
}

function clampThresholds(
  raw?: Partial<{ maxLatencyMs: number; minDownloadMbps: number; minUploadMbps: number }>,
): { maxLatencyMs: number; minDownloadMbps: number; minUploadMbps: number } {
  const lat = Number(raw?.maxLatencyMs ?? DEFAULT_THRESHOLDS.maxLatencyMs);
  const dl = Number(raw?.minDownloadMbps ?? DEFAULT_THRESHOLDS.minDownloadMbps);
  const ul = Number(raw?.minUploadMbps ?? DEFAULT_THRESHOLDS.minUploadMbps);
  return {
    maxLatencyMs: Number.isFinite(lat) ? Math.max(20, Math.min(5000, Math.round(lat))) : DEFAULT_THRESHOLDS.maxLatencyMs,
    minDownloadMbps: Number.isFinite(dl) ? Math.max(0, Math.min(10000, Number(dl.toFixed(1)))) : DEFAULT_THRESHOLDS.minDownloadMbps,
    minUploadMbps: Number.isFinite(ul) ? Math.max(0, Math.min(10000, Number(ul.toFixed(1)))) : DEFAULT_THRESHOLDS.minUploadMbps,
  };
}

function normalizeLoadedState(parsed: PersistedState): PersistedState {
  const profiles = (parsed.profiles ?? []).map((p) => ({
    ...p,
    originType: p.originType ?? resolveProfileOriginType(p),
  }));
  const fallbackRef =
    profiles.find((p) => p.id === 'addr-de-fra-01')?.id ?? profiles[0]?.id ?? null;
  const referenceProfileId =
    parsed.settings?.referenceProfileId !== undefined
      ? parsed.settings.referenceProfileId &&
        profiles.some((p) => p.id === parsed.settings.referenceProfileId)
        ? parsed.settings.referenceProfileId
        : fallbackRef
      : fallbackRef;
  const settings = {
    useFixedPortLease: parsed.settings?.useFixedPortLease ?? true,
    useAtomicRuleSwap: parsed.settings?.useAtomicRuleSwap ?? true,
    keepRuleSetRefsLocked: parsed.settings?.keepRuleSetRefsLocked ?? true,
    syncDirectDomainsPath: parsed.settings?.syncDirectDomainsPath ?? true,
    probeStepDelayMs: parsed.settings?.probeStepDelayMs ?? 280,
    concurrency: clampConcurrency(parsed.settings?.concurrency),
    referenceProfileId,
    thresholds: clampThresholds(parsed.settings?.thresholds),
  };
  const defaultSeedProfiles = createInitialSeedState().routeProfiles ?? [];
  const routeProfiles =
    Array.isArray(parsed.routeProfiles) && parsed.routeProfiles.length > 0
      ? parsed.routeProfiles
      : defaultSeedProfiles;
  const activeRouteProfileId =
    parsed.activeRouteProfileId &&
    routeProfiles.some((rp) => rp.id === parsed.activeRouteProfileId)
      ? parsed.activeRouteProfileId
      : routeProfiles.find((rp) => rp.active)?.id ?? routeProfiles[0]?.id ?? 'route-default';
  return {
    ...parsed,
    profiles,
    routeProfiles,
    activeRouteProfileId,
    settings,
  };
}

function loadStateFromDisk(): PersistedState {
  ensureDataDir();
  if (!fs.existsSync(STATE_FILE)) {
    const seed = createInitialSeedState();
    saveStateToDisk(seed);
    return seed;
  }
  try {
    const raw = fs.readFileSync(STATE_FILE, 'utf-8');
    let parsed = normalizeLoadedState(JSON.parse(raw) as PersistedState);
    if (parsed.checkpoint && (parsed.checkpoint.status === 'running' || parsed.checkpoint.status === 'paused')) {
      const wasRunning = parsed.checkpoint.status === 'running';
      parsed.checkpoint = {
        ...parsed.checkpoint,
        status: 'paused',
        activeWorkerIds: [],
        concurrency: clampConcurrency(parsed.checkpoint.concurrency ?? parsed.settings.concurrency),
        pausedAt: parsed.checkpoint.pausedAt ?? new Date().toISOString(),
        recoveredFromDisk: true,
      };
      appendLog(
        parsed,
        'warn',
        'pipeline',
        wasRunning
          ? `Восстановлен прерванный прогресс (${parsed.checkpoint.mode}) после перезапуска сервера. Нажмите «Продолжить» для допроверки.`
          : `Загружен сохранённый чекпоинт (${parsed.checkpoint.mode}) на паузе.`,
      );
      saveStateToDisk(parsed);
    }
    return parsed;
  } catch {
    const seed = createInitialSeedState();
    saveStateToDisk(seed);
    return seed;
  }
}

let saveDebounceTimer: NodeJS.Timeout | null = null;
let pendingSaveState: PersistedState | null = null;

function writeStateSync(targetState: PersistedState): void {
  ensureDataDir();
  const tmpFile = `${STATE_FILE}.tmp`;
  fs.writeFileSync(tmpFile, JSON.stringify(targetState, null, 2), 'utf-8');
  fs.renameSync(tmpFile, STATE_FILE);
}

function saveStateToDisk(nextState: PersistedState): void {
  if (saveDebounceTimer) {
    clearTimeout(saveDebounceTimer);
    saveDebounceTimer = null;
  }
  pendingSaveState = null;
  writeStateSync(nextState);
}

function scheduleSaveStateToDisk(nextState: PersistedState, delayMs = 1500): void {
  pendingSaveState = nextState;
  if (saveDebounceTimer) return;
  saveDebounceTimer = setTimeout(() => {
    saveDebounceTimer = null;
    if (pendingSaveState) {
      const toWrite = pendingSaveState;
      pendingSaveState = null;
      writeStateSync(toWrite);
    }
  }, delayMs);
}

let state: PersistedState = loadStateFromDisk();
let runnerTimer: NodeJS.Timeout | null = null;
let activeScheduleJobId: string | null = null;

function isRunnerActive(ckpt: PipelineCheckpoint | null): boolean {
  return ckpt !== null && (ckpt.status === 'running' || ckpt.status === 'paused');
}

function scheduleNextStep(): void {
  if (runnerTimer) {
    clearTimeout(runnerTimer);
    runnerTimer = null;
  }
  if (!state.checkpoint || state.checkpoint.status !== 'running') {
    return;
  }
  const delay = Math.max(80, Math.min(2000, state.settings.probeStepDelayMs || 280));
  runnerTimer = setTimeout(() => {
    runOnePipelineTick();
  }, delay);
}

function finishActiveScheduleIfAny(success: boolean, errMsg?: string): void {
  if (!activeScheduleJobId) return;
  const id = activeScheduleJobId;
  activeScheduleJobId = null;
  state.schedules = state.schedules.map((job) =>
    job.id === id ? markScheduleCompleted(job, success, errMsg) : job,
  );
}

function resolveReferenceProfile(refId?: string | null): ProfileAddress | null {
  const id = refId !== undefined ? refId : state.settings.referenceProfileId;
  if (!id) return null;
  return state.profiles.find((p) => p.id === id) ?? null;
}

function runOnePipelineTick(): void {
  if (!state.checkpoint || state.checkpoint.status !== 'running') {
    return;
  }

  const threads = clampConcurrency(state.checkpoint.concurrency ?? state.settings.concurrency);
  const currentStage = state.checkpoint.stages[state.checkpoint.currentStageIndex];
  const pendingCount = currentStage
    ? state.checkpoint.stageStates[currentStage]?.pendingIds.length ?? 0
    : 0;
  const slotsNeeded = Math.max(1, Math.min(threads, pendingCount || 1));

  const stepOwnerId = `probe-${state.checkpoint.runId}`;
  if (state.settings.useFixedPortLease) {
    try {
      const alloc = allocateUniquePorts(state.portLeases, slotsNeeded, 'probe_http', stepOwnerId);
      state.portLeases = alloc.nextLeases;
    } catch (err) {
      appendLog(state, 'error', 'ports', err instanceof Error ? err.message : 'Port lease error');
    }
  }

  const refProfile = resolveReferenceProfile(
    state.checkpoint.referenceProfileId ?? state.settings.referenceProfileId,
  );

  const result = stepPipelineBatch(
    state.checkpoint,
    state.profiles,
    threads,
    undefined,
    undefined,
    refProfile,
  );
  state.checkpoint = result.checkpoint;

  if (result.updatedProfiles.length > 0) {
    const byId = new Map(result.updatedProfiles.map((p) => [p.id, p]));
    state.profiles = state.profiles.map((p) => byId.get(p.id) ?? p);
  }

  if (state.settings.useFixedPortLease) {
    state.portLeases = releasePortsByOwner(state.portLeases, stepOwnerId);
  }

  if (state.checkpoint.status === 'completed') {
    const progress = computeCheckpointProgress(state.checkpoint);
    appendLog(
      state,
      'info',
      'pipeline',
      `Прогон ${state.checkpoint.mode} завершён (${threads} пот.): обработано ${progress.completedSteps} шагов.`,
    );
    finishActiveScheduleIfAny(true);
    saveStateToDisk(state);
    // Check immediately if a queued schedule was waiting for this run to complete
    processSchedulerTick();
    return;
  }

  scheduleSaveStateToDisk(state, 1500);
  scheduleNextStep();
}

function startPipelineRun(args: {
  mode: TestRunMode;
  targetIds?: string[];
  thresholds?: typeof DEFAULT_THRESHOLDS;
  scheduleJobId?: string;
}): { ok: boolean; error?: string } {
  if (state.checkpoint && (state.checkpoint.status === 'running' || state.checkpoint.status === 'paused')) {
    return {
      ok: false,
      error: 'Уже есть активный или приостановленный прогон. Продолжите или остановите его.',
    };
  }

  const targets =
    args.targetIds && args.targetIds.length > 0
      ? args.targetIds
      : state.profiles.map((p) => p.id);

  if (targets.length === 0) {
    return { ok: false, error: 'Нет адресов для тестирования.' };
  }

  const concurrency = clampConcurrency(state.settings.concurrency);
  const refProfile = resolveReferenceProfile(state.settings.referenceProfileId);

  activeScheduleJobId = args.scheduleJobId ?? null;
  state.checkpoint = createPipelineCheckpoint({
    runId: `run-${Date.now()}`,
    mode: args.mode,
    targetIds: targets,
    thresholds: clampThresholds(args.thresholds ?? state.settings.thresholds),
    concurrency,
    referenceProfileId: refProfile?.id ?? null,
    referenceProfileName: refProfile?.name,
    referenceGroupName: refProfile?.groupName,
  });

  const refDesc = refProfile
    ? ` · эталон: ${refProfile.name} [${refProfile.groupName}]`
    : '';
  appendLog(
    state,
    'info',
    'pipeline',
    `Запущен режим "${args.mode}" для ${targets.length} адресов (${concurrency} пот.${refDesc}).`,
  );
  saveStateToDisk(state);
  scheduleNextStep();
  return { ok: true };
}

let poolPullSeq = 0;

function executePoolRefresh(sourceIds?: string[]): {
  addedCount: number;
  addedIds: string[];
  updatedSources: number;
} {
  const now = new Date().toISOString();
  let addedCount = 0;
  const addedIds: string[] = [];
  let updatedSources = 0;

  const regionCatalog: Array<{
    prefix: string;
    country: string;
    domain: string;
    protocol: ProtocolType;
    port: number;
    lat: number;
    dl: number;
    ul: number;
  }> = [
    { prefix: 'SGP-Edge', country: 'SG', domain: 'apac-relay.net', protocol: 'vless', port: 443, lat: 138, dl: 88.5, ul: 29.4 },
    { prefix: 'ZRH-Swiss', country: 'CH', domain: 'alpine-gw.ch', protocol: 'hysteria2', port: 8443, lat: 49, dl: 131.0, ul: 47.2 },
    { prefix: 'CA-Tor', country: 'CA', domain: 'maple-node.ca', protocol: 'trojan', port: 443, lat: 122, dl: 74.8, ul: 24.5 },
    { prefix: 'NL-Rtm', country: 'NL', domain: 'delta-core.nl', protocol: 'vless', port: 443, lat: 44, dl: 156.2, ul: 58.1 },
    { prefix: 'SE-Sto', country: 'SE', domain: 'nordic-edge.se', protocol: 'tuic', port: 8443, lat: 52, dl: 118.4, ul: 41.0 },
    { prefix: 'DE-Muc', country: 'DE', domain: 'bavaria-transit.de', protocol: 'shadowsocks', port: 8388, lat: 46, dl: 109.7, ul: 36.8 },
    { prefix: 'FR-Par', country: 'FR', domain: 'seine-relay.fr', protocol: 'vless', port: 2053, lat: 58, dl: 96.3, ul: 33.4 },
  ];

  const existingHostPorts = new Set(state.profiles.map((p) => `${p.host}:${p.port}`));
  const MAX_POOL_PROFILES = 60;
  const newProfiles: ProfileAddress[] = [];

  state.poolSources = state.poolSources.map((src) => {
    if (!src.enabled || (sourceIds && sourceIds.length > 0 && !sourceIds.includes(src.id))) {
      return src;
    }
    updatedSources += 1;

    let srcAdded = 0;
    if (state.profiles.length + newProfiles.length < MAX_POOL_PROFILES) {
      const maxAttempts = regionCatalog.length * 10;
      for (let attempt = 0; attempt < maxAttempts; attempt += 1) {
        poolPullSeq += 1;
        const tpl = regionCatalog[poolPullSeq % regionCatalog.length];
        const num = poolPullSeq + 10;
        const host = `${tpl.country.toLowerCase()}-pool-${num}.${tpl.domain}`;
        const key = `${host}:${tpl.port}`;

        if (!existingHostPorts.has(key)) {
          existingHostPorts.add(key);
          const id = `addr-pool-${Date.now().toString(36)}-${num}`;
          const protoLabel = tpl.protocol === 'hysteria2' ? 'Hy2' : tpl.protocol.toUpperCase();
          const created: ProfileAddress = {
            id,
            name: `${tpl.prefix}-${num} · ${protoLabel}`,
            protocol: tpl.protocol,
            host,
            port: tpl.port,
            country: tpl.country,
            groupId: 'grp-pool',
            groupName: 'PHANTOM · Pool',
            sourceName: src.name,
            originType: 'pool',
            originDetail: src.url,
            latencyMs: null,
            downloadMbps: null,
            uploadMbps: null,
            markers: createEmptyMarkers(),
            probeProfile: {
              baseLatencyMs: tpl.lat,
              baseDownloadMbps: tpl.dl,
              baseUploadMbps: tpl.ul,
              directReachable: true,
              chainReachable: true,
              aiStudioOk: true,
              youtubeOk: true,
              telegramOk: true,
            },
            updatedAt: now,
          };
          newProfiles.push(created);
          addedIds.push(id);
          addedCount += 1;
          srcAdded = 1;
          break;
        }
      }
    }

    return {
      ...src,
      lastRefreshAt: now,
      lastStatus: 'ok',
      importedCount: src.importedCount + srcAdded,
      errorMessage: undefined,
    };
  });

  if (newProfiles.length > 0) {
    state.profiles = [...newProfiles, ...state.profiles];
  }

  appendLog(
    state,
    'info',
    'pool',
    `Обновление пула: опрошено источников ${updatedSources}, добавлено новых адресов: ${addedCount}.`,
  );
  saveStateToDisk(state);
  return { addedCount, addedIds, updatedSources };
}

function dispatchScheduleJob(job: ScheduleJob): { ok: boolean; queued?: boolean; error?: string } {
  const busy = isRunnerActive(state.checkpoint);
  if (busy) {
    if (job.collisionPolicy === 'queue') {
      state.schedules = state.schedules.map((j) =>
        j.id === job.id
          ? {
              ...j,
              lastStatus: 'queued',
              queuedSince: j.queuedSince ?? new Date().toISOString(),
              lastAttemptAt: new Date().toISOString(),
            }
          : j,
      );
      appendLog(
        state,
        'warn',
        'scheduler',
        `Задача "${job.name}" поставлена в очередь (пайплайн занят, без потери интервала).`,
      );
      saveStateToDisk(state);
      return { ok: true, queued: true };
    }
    return { ok: false, error: 'Пайплайн занят, политика коллизий = skip.' };
  }

  const targetProfiles =
    job.targetGroupId === 'all'
      ? state.profiles
      : state.profiles.filter((p) => p.groupId === job.targetGroupId);
  const targetIds = targetProfiles.map((p) => p.id);
  const mode = job.testMode ?? 'pipeline';

  if (job.kind === 'pool_update') {
    const refresh = executePoolRefresh();
    if (job.runPipelineAfterPoolUpdate) {
      const updatedTargets =
        job.targetGroupId === 'all'
          ? state.profiles.map((p) => p.id)
          : state.profiles.filter((p) => p.groupId === job.targetGroupId).map((p) => p.id);
      const started = startPipelineRun({
        mode,
        targetIds: updatedTargets,
        scheduleJobId: job.id,
      });
      if (!started.ok) {
        state.schedules = state.schedules.map((j) =>
          j.id === job.id ? markScheduleCompleted(j, false, started.error) : j,
        );
        saveStateToDisk(state);
        return { ok: false, error: started.error };
      }
      appendLog(
        state,
        'info',
        'scheduler',
        `Расписание "${job.name}": пул обновлён (+${refresh.addedCount}), запущен автотест (${mode}).`,
      );
      return { ok: true };
    }

    state.schedules = state.schedules.map((j) =>
      j.id === job.id ? markScheduleCompleted(j, true) : j,
    );
    saveStateToDisk(state);
    return { ok: true };
  }

  const started = startPipelineRun({
    mode,
    targetIds,
    scheduleJobId: job.id,
  });
  if (!started.ok) {
    return { ok: false, error: started.error };
  }
  appendLog(
    state,
    'info',
    'scheduler',
    `Запущена плановая проверка "${job.name}" (${mode}, ${targetIds.length} адресов).`,
  );
  return { ok: true };
}

function processSchedulerTick(now: Date = new Date()): {
  dispatchedJobId: string | null;
  queuedJobIds: string[];
} {
  const busy = isRunnerActive(state.checkpoint);
  const evaluation = evaluateSchedules(state.schedules, busy, now);
  state.schedules = evaluation.updatedJobs;

  if (evaluation.queuedJobIds.length > 0) {
    appendLog(
      state,
      'warn',
      'scheduler',
      `Коллизия расписания: задач в очереди ${evaluation.queuedJobIds.length} (не сброшены).`,
    );
  }

  if (evaluation.dispatchedJobId) {
    const job = state.schedules.find((j) => j.id === evaluation.dispatchedJobId);
    if (job) {
      dispatchScheduleJob(job);
    }
  } else if (evaluation.changed) {
    saveStateToDisk(state);
  }

  return {
    dispatchedJobId: evaluation.dispatchedJobId,
    queuedJobIds: evaluation.queuedJobIds,
  };
}

function buildApiPayload() {
  return {
    state,
    ruleAudit: diagnoseRulesAndPorts(state.routingRules, state.portLeases, state.settings),
    auditFindings: PHANTOM_AUDIT_FINDINGS,
  };
}

async function createApp() {
  const app = express();
  app.use(express.json({ limit: '1mb' }));

  app.get('/api/health', (_req, res) => {
    res.json({ ok: true, runnerStatus: state.checkpoint?.status ?? 'idle' });
  });

  app.get('/api/state', (_req, res) => {
    res.json(buildApiPayload());
  });

  app.post('/api/profiles', (req, res) => {
    const body = req.body as Partial<ProfileAddress>;
    const name = String(body.name ?? '').trim();
    const host = String(body.host ?? '').trim();
    const port = Number(body.port ?? 443);
    const protocol = (body.protocol ?? 'vless') as ProtocolType;
    const country = String(body.country ?? 'XX').trim().toUpperCase() || 'XX';
    const originType = (body.originType ?? 'manual') as OriginType;
    const groupId = String(body.groupId ?? '').trim() || 'grp-manual';
    const groupName = String(body.groupName ?? '').trim() || (groupId === 'grp-pool' ? 'PHANTOM · Pool' : groupId === 'grp-us' ? 'US · Low-Block' : 'Локальные / Ручные');
    const sourceName = String(body.sourceName ?? '').trim() || (originType === 'manual' ? 'Ручной ввод' : 'Импорт');

    if (!name || !host || !Number.isFinite(port) || port < 1 || port > 65535) {
      res.status(400).json({ error: 'Укажите корректное имя, хост и порт (1..65535).' });
      return;
    }

    const now = new Date().toISOString();
    const created: ProfileAddress = {
      id: `addr-${Date.now()}-${Math.random().toString(36).slice(2, 6)}`,
      name,
      protocol,
      host,
      port,
      country,
      groupId,
      groupName,
      sourceName,
      originType,
      originDetail: body.originDetail || (originType === 'manual' ? 'Добавлен оператором вручную' : undefined),
      latencyMs: null,
      downloadMbps: null,
      uploadMbps: null,
      markers: createEmptyMarkers(),
      updatedAt: now,
    };
    state.profiles = [created, ...state.profiles];
    appendLog(state, 'info', 'pool', `Добавлен адрес ${name} (${host}:${port}) [${sourceName} → ${groupName}].`);
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.delete('/api/profiles/:id', (req, res) => {
    const id = req.params.id;
    state.profiles = state.profiles.filter((p) => p.id !== id);
    if (state.settings.referenceProfileId === id) {
      const fallback = state.profiles[0] ?? null;
      state.settings = {
        ...state.settings,
        referenceProfileId: fallback?.id ?? null,
      };
      if (state.checkpoint && (state.checkpoint.status === 'running' || state.checkpoint.status === 'paused')) {
        state.checkpoint = {
          ...state.checkpoint,
          referenceProfileId: fallback?.id ?? null,
          referenceProfileName: fallback?.name,
          referenceGroupName: fallback?.groupName,
        };
      }
      appendLog(
        state,
        'warn',
        'pipeline',
        `Удалён активный эталонный сервер; переключён на ${fallback?.name ?? 'отсутствует'}.`,
      );
    }
    if (state.checkpoint && (state.checkpoint.status === 'running' || state.checkpoint.status === 'paused')) {
      const nextStageStates = { ...state.checkpoint.stageStates };
      for (const stage of state.checkpoint.stages) {
        nextStageStates[stage] = {
          ...nextStageStates[stage],
          pendingIds: nextStageStates[stage].pendingIds.filter((pid) => pid !== id),
        };
      }
      state.checkpoint = {
        ...state.checkpoint,
        targetIds: state.checkpoint.targetIds.filter((pid) => pid !== id),
        activeWorkerIds: (state.checkpoint.activeWorkerIds ?? []).filter((pid) => pid !== id),
        stageStates: nextStageStates,
      };
    }
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.post('/api/profiles/import', (req, res) => {
    const body = (req.body ?? {}) as {
      rawText?: string;
      groupId?: string;
      groupName?: string;
      sourceName?: string;
    };
    const rawText = String(body.rawText ?? '');
    if (!rawText.trim()) {
      res.status(400).json({ error: 'Вставьте хотя бы одну ссылку (vless/trojan/hy2/vmess/ss/tuic) или Base64-подписку.' });
      return;
    }

    const { parsed, invalidLines } = parseShareLinks(rawText, {
      groupId: body.groupId,
      groupName: body.groupName,
      sourceName: body.sourceName,
      originType: 'import',
    });

    const existingHostPorts = new Set(state.profiles.map((p) => `${p.host}:${p.port}`));
    const now = new Date().toISOString();
    const added: ProfileAddress[] = [];
    let skippedDuplicates = 0;

    for (let i = 0; i < parsed.length; i += 1) {
      const item = parsed[i];
      const key = `${item.host}:${item.port}`;
      if (existingHostPorts.has(key)) {
        skippedDuplicates += 1;
        continue;
      }
      existingHostPorts.add(key);
      added.push({
        id: `addr-imp-${Date.now().toString(36)}-${i}-${Math.random().toString(36).slice(2, 5)}`,
        name: item.name,
        protocol: item.protocol,
        host: item.host,
        port: item.port,
        country: item.country,
        groupId: item.groupId,
        groupName: item.groupName,
        sourceName: item.sourceName,
        originType: 'import',
        originDetail: item.originDetail,
        rawUri: item.rawUri,
        latencyMs: null,
        downloadMbps: null,
        uploadMbps: null,
        markers: createEmptyMarkers(),
        updatedAt: now,
      });
    }

    if (added.length > 0) {
      state.profiles = [...added, ...state.profiles];
    }

    appendLog(
      state,
      added.length > 0 ? 'info' : 'warn',
      'pool',
      `Пакетный импорт: добавлено ${added.length}, дубликатов пропущено ${skippedDuplicates}, ошибок формата ${invalidLines.length}.`,
    );
    saveStateToDisk(state);
    res.json({
      ...buildApiPayload(),
      importSummary: {
        addedCount: added.length,
        skippedDuplicates,
        invalidCount: invalidLines.length,
        invalidLines: invalidLines.slice(0, 10),
      },
    });
  });

  app.post('/api/profiles/batch', (req, res) => {
    const body = (req.body ?? {}) as {
      ids?: string[];
      action?: 'delete' | 'move_group';
      groupId?: string;
      groupName?: string;
    };
    const ids = Array.isArray(body.ids) ? body.ids.filter((x) => typeof x === 'string' && x) : [];
    if (ids.length === 0) {
      res.status(400).json({ error: 'Не выбраны адреса для пакетной операции.' });
      return;
    }
    const idSet = new Set(ids);

    if (body.action === 'move_group') {
      const targetGroupId = String(body.groupId ?? '').trim() || 'grp-manual';
      const targetGroupName =
        String(body.groupName ?? '').trim() ||
        state.profiles.find((p) => p.groupId === targetGroupId)?.groupName ||
        (targetGroupId === 'grp-pool'
          ? 'PHANTOM · Pool'
          : targetGroupId === 'grp-import'
            ? 'Импортированные'
            : 'Локальные / Ручные');
      const now = new Date().toISOString();
      let movedCount = 0;
      state.profiles = state.profiles.map((p) => {
        if (!idSet.has(p.id)) return p;
        movedCount += 1;
        return { ...p, groupId: targetGroupId, groupName: targetGroupName, updatedAt: now };
      });
      appendLog(
        state,
        'info',
        'pool',
        `Перемещено адресов: ${movedCount} → группа «${targetGroupName}».`,
      );
      saveStateToDisk(state);
      res.json(buildApiPayload());
      return;
    }

    if (body.action === 'delete') {
      const before = state.profiles.length;
      state.profiles = state.profiles.filter((p) => !idSet.has(p.id));
      const deletedCount = before - state.profiles.length;

      if (state.settings.referenceProfileId && idSet.has(state.settings.referenceProfileId)) {
        const fallback = state.profiles[0] ?? null;
        state.settings = {
          ...state.settings,
          referenceProfileId: fallback?.id ?? null,
        };
        if (state.checkpoint && (state.checkpoint.status === 'running' || state.checkpoint.status === 'paused')) {
          state.checkpoint = {
            ...state.checkpoint,
            referenceProfileId: fallback?.id ?? null,
            referenceProfileName: fallback?.name,
            referenceGroupName: fallback?.groupName,
          };
        }
      }

      if (state.checkpoint && (state.checkpoint.status === 'running' || state.checkpoint.status === 'paused')) {
        const nextStageStates = { ...state.checkpoint.stageStates };
        for (const stage of state.checkpoint.stages) {
          nextStageStates[stage] = {
            ...nextStageStates[stage],
            pendingIds: nextStageStates[stage].pendingIds.filter((pid) => !idSet.has(pid)),
          };
        }
        state.checkpoint = {
          ...state.checkpoint,
          targetIds: state.checkpoint.targetIds.filter((pid) => !idSet.has(pid)),
          activeWorkerIds: (state.checkpoint.activeWorkerIds ?? []).filter((pid) => !idSet.has(pid)),
          stageStates: nextStageStates,
        };
      }

      appendLog(state, 'warn', 'pool', `Пакетно удалено адресов: ${deletedCount}.`);
      saveStateToDisk(state);
      res.json(buildApiPayload());
      return;
    }

    res.status(400).json({ error: 'Неизвестное пакетное действие.' });
  });

  app.post('/api/profiles/reset-markers', (req, res) => {
    const { targetIds } = (req.body ?? {}) as { targetIds?: string[] };
    const set = targetIds && targetIds.length > 0 ? new Set(targetIds) : null;
    const now = new Date().toISOString();
    state.profiles = state.profiles.map((p) => {
      if (set && !set.has(p.id)) return p;
      return {
        ...p,
        latencyMs: null,
        downloadMbps: null,
        uploadMbps: null,
        markers: createEmptyMarkers(),
        updatedAt: now,
      };
    });
    appendLog(state, 'info', 'pipeline', 'Критерии тестирования в БД сброшены для повторного прогона.');
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.patch('/api/settings', (req, res) => {
    const patch = (req.body ?? {}) as Partial<PersistedState['settings']>;
    const prevConcurrency = clampConcurrency(state.settings.concurrency);
    const nextConcurrency =
      patch.concurrency !== undefined ? clampConcurrency(patch.concurrency) : prevConcurrency;
    const nextRefId =
      patch.referenceProfileId !== undefined
        ? patch.referenceProfileId && state.profiles.some((p) => p.id === patch.referenceProfileId)
          ? patch.referenceProfileId
          : null
        : state.settings.referenceProfileId ?? null;

    const nextThresholds =
      patch.thresholds !== undefined
        ? clampThresholds({ ...state.settings.thresholds, ...patch.thresholds })
        : clampThresholds(state.settings.thresholds);

    state.settings = {
      ...state.settings,
      ...patch,
      concurrency: nextConcurrency,
      referenceProfileId: nextRefId,
      thresholds: nextThresholds,
    };

    if (patch.thresholds !== undefined) {
      appendLog(
        state,
        'info',
        'pipeline',
        `Обновлены пороги БД: Ping ≤ ${nextThresholds.maxLatencyMs}мс, DL ≥ ${nextThresholds.minDownloadMbps} Мбит/с, UL ≥ ${nextThresholds.minUploadMbps} Мбит/с.`,
      );
    }

    if (patch.concurrency !== undefined && state.checkpoint && (state.checkpoint.status === 'running' || state.checkpoint.status === 'paused')) {
      state.checkpoint = updateCheckpointConcurrency(state.checkpoint, nextConcurrency);
      appendLog(
        state,
        'info',
        'pipeline',
        `Live-изменение потоков: ${prevConcurrency} → ${nextConcurrency}.`,
      );
      if (state.checkpoint.status === 'running') {
        scheduleNextStep();
      }
    }

    if (patch.referenceProfileId !== undefined) {
      const ref = resolveReferenceProfile(nextRefId);
      if (state.checkpoint && (state.checkpoint.status === 'running' || state.checkpoint.status === 'paused')) {
        state.checkpoint = {
          ...state.checkpoint,
          referenceProfileId: ref?.id ?? null,
          referenceProfileName: ref?.name,
          referenceGroupName: ref?.groupName,
          updatedAt: new Date().toISOString(),
        };
      }
      appendLog(
        state,
        'info',
        'pipeline',
        ref
          ? `Эталонный сервер обновлён: ${ref.name} (группа «${ref.groupName}», доступен для всех групп).`
          : 'Эталонный сервер сброшен.',
      );
    }

    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.post('/api/runner/concurrency', (req, res) => {
    const raw = Number((req.body ?? {}).concurrency);
    if (!Number.isFinite(raw)) {
      res.status(400).json({ error: 'Укажите число потоков (1–32).' });
      return;
    }
    const prev = clampConcurrency(state.settings.concurrency);
    const next = clampConcurrency(raw);
    state.settings = {
      ...state.settings,
      concurrency: next,
    };
    if (state.checkpoint && (state.checkpoint.status === 'running' || state.checkpoint.status === 'paused')) {
      state.checkpoint = updateCheckpointConcurrency(state.checkpoint, next);
      appendLog(
        state,
        'info',
        'pipeline',
        `Количество потоков изменено в live-режиме: ${prev} → ${next}.`,
      );
      if (state.checkpoint.status === 'running') {
        scheduleNextStep();
      }
    } else {
      appendLog(state, 'info', 'pipeline', `Установлено количество потоков: ${next}.`);
    }
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.post('/api/runner/start', (req, res) => {
    const { mode = 'pipeline', targetIds, thresholds } = (req.body ?? {}) as {
      mode?: TestRunMode;
      targetIds?: string[];
      thresholds?: typeof DEFAULT_THRESHOLDS;
    };
    const started = startPipelineRun({ mode, targetIds, thresholds });
    if (!started.ok) {
      res.status(409).json({ error: started.error, ...buildApiPayload() });
      return;
    }
    res.json(buildApiPayload());
  });

  app.post('/api/runner/pause', (_req, res) => {
    if (!state.checkpoint || state.checkpoint.status !== 'running') {
      res.status(400).json({ error: 'Нет активного выполняющегося прогона.', ...buildApiPayload() });
      return;
    }
    if (runnerTimer) {
      clearTimeout(runnerTimer);
      runnerTimer = null;
    }
    state.checkpoint = pausePipelineCheckpoint(state.checkpoint);
    const progress = computeCheckpointProgress(state.checkpoint);
    appendLog(
      state,
      'warn',
      'pipeline',
      `Пауза выполнена (${state.checkpoint.mode}, этап ${progress.currentStage}, сохранено ${progress.completedSteps}/${progress.totalSteps}).`,
    );
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.post('/api/runner/resume', (_req, res) => {
    if (!state.checkpoint || state.checkpoint.status !== 'paused') {
      res.status(400).json({ error: 'Нет приостановленного чекпоинта.', ...buildApiPayload() });
      return;
    }
    state.checkpoint = resumePipelineCheckpoint({
      ...state.checkpoint,
      concurrency: clampConcurrency(state.settings.concurrency ?? state.checkpoint.concurrency),
    });
    appendLog(
      state,
      'info',
      'pipeline',
      `Возобновлён прогон ${state.checkpoint.mode} (${state.checkpoint.concurrency} пот.) с сохранённой позиции.`,
    );
    saveStateToDisk(state);
    scheduleNextStep();
    res.json(buildApiPayload());
  });

  app.post('/api/runner/abort', (_req, res) => {
    if (!state.checkpoint) {
      res.json(buildApiPayload());
      return;
    }
    if (runnerTimer) {
      clearTimeout(runnerTimer);
      runnerTimer = null;
    }
    state.checkpoint = abortPipelineCheckpoint(state.checkpoint);
    finishActiveScheduleIfAny(false, 'Aborted by operator');
    appendLog(state, 'warn', 'pipeline', 'Текущий прогон остановлен пользователем.');
    saveStateToDisk(state);
    processSchedulerTick();
    res.json(buildApiPayload());
  });

  app.post('/api/runner/clear-checkpoint', (_req, res) => {
    if (state.checkpoint && state.checkpoint.status === 'running') {
      res.status(409).json({ error: 'Сначала поставьте на паузу или остановите прогон.' });
      return;
    }
    state.checkpoint = null;
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.post('/api/pool/sources', (req, res) => {
    const body = req.body as Partial<PoolSource>;
    const name = String(body.name ?? '').trim();
    const url = String(body.url ?? '').trim();
    if (!name || !url) {
      res.status(400).json({ error: 'Название и URL источника обязательны.' });
      return;
    }
    const created: PoolSource = {
      id: `src-${Date.now()}`,
      name,
      url,
      enabled: body.enabled ?? true,
      lastRefreshAt: null,
      lastStatus: 'never',
      importedCount: 0,
    };
    state.poolSources = [...state.poolSources, created];
    appendLog(state, 'info', 'pool', `Добавлен источник пула "${name}".`);
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.patch('/api/pool/sources/:id', (req, res) => {
    const id = req.params.id;
    const patch = (req.body ?? {}) as Partial<PoolSource>;
    state.poolSources = state.poolSources.map((src) =>
      src.id === id ? { ...src, ...patch } : src,
    );
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.delete('/api/pool/sources/:id', (req, res) => {
    const id = req.params.id;
    state.poolSources = state.poolSources.filter((src) => src.id !== id);
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.post('/api/pool/refresh', (req, res) => {
    const {
      sourceIds,
      runTestAfter = false,
      mode = 'pipeline',
      targetGroupId = 'all',
    } = (req.body ?? {}) as {
      sourceIds?: string[];
      runTestAfter?: boolean;
      mode?: TestRunMode;
      targetGroupId?: string;
    };
    const refresh = executePoolRefresh(sourceIds);
    if (runTestAfter) {
      const targetIds =
        targetGroupId === 'all'
          ? state.profiles.map((p) => p.id)
          : state.profiles.filter((p) => p.groupId === targetGroupId).map((p) => p.id);
      const started = startPipelineRun({ mode, targetIds });
      if (!started.ok) {
        res.status(409).json({ error: started.error, ...buildApiPayload() });
        return;
      }
    }
    res.json(buildApiPayload());
  });

  app.post('/api/scheduler/jobs', (req, res) => {
    const body = req.body as Partial<ScheduleJob>;
    const name = String(body.name ?? '').trim();
    if (!name) {
      res.status(400).json({ error: 'Укажите название расписания.' });
      return;
    }
    const job: ScheduleJob = {
      id: `sched-${Date.now()}`,
      name,
      kind: body.kind ?? 'pool_update',
      testMode: body.testMode ?? 'pipeline',
      enabled: body.enabled ?? true,
      cadence: body.cadence ?? 'interval',
      intervalMinutes: Math.max(1, Number(body.intervalMinutes ?? 120)),
      dailyTimeHHMM: String(body.dailyTimeHHMM ?? '04:30'),
      targetGroupId: body.targetGroupId || 'all',
      runPipelineAfterPoolUpdate: Boolean(body.runPipelineAfterPoolUpdate),
      collisionPolicy: body.collisionPolicy ?? 'queue',
      lastRunAt: null,
      lastAttemptAt: null,
      lastStatus: 'never',
      queuedSince: null,
      nextDueAt: null,
    };
    job.nextDueAt = computeNextDueAt(job);
    state.schedules = [...state.schedules, job];
    appendLog(state, 'info', 'scheduler', `Создано расписание "${job.name}" (${job.kind}).`);
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.patch('/api/scheduler/jobs/:id', (req, res) => {
    const id = req.params.id;
    const patch = req.body as Partial<ScheduleJob>;
    state.schedules = state.schedules.map((j) => {
      if (j.id !== id) return j;
      const merged: ScheduleJob = {
        ...j,
        ...patch,
        intervalMinutes: Math.max(1, Number(patch.intervalMinutes ?? j.intervalMinutes)),
      };
      merged.nextDueAt = computeNextDueAt(merged);
      return merged;
    });
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.delete('/api/scheduler/jobs/:id', (req, res) => {
    const id = req.params.id;
    state.schedules = state.schedules.filter((j) => j.id !== id);
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.post('/api/scheduler/jobs/:id/run', (req, res) => {
    const id = req.params.id;
    const job = state.schedules.find((j) => j.id === id);
    if (!job) {
      res.status(404).json({ error: 'Расписание не найдено.' });
      return;
    }
    const result = dispatchScheduleJob(job);
    if (!result.ok) {
      res.status(409).json({ error: result.error, ...buildApiPayload() });
      return;
    }
    res.json(buildApiPayload());
  });

  app.post('/api/scheduler/tick', (_req, res) => {
    processSchedulerTick();
    res.json(buildApiPayload());
  });

  app.post('/api/diagnostics/simulate-fault', (_req, res) => {
    const fault = simulateLegacyFault(state.routingRules, state.settings);
    state.routingRules = fault.rules;
    state.settings = fault.settings;
    appendLog(
      state,
      'error',
      'rules',
      'Сбой PHANTOM: LocalRuleSet::Cleanup() обнулил phantom-direct-domains (refs=0) и путь не совпал с config/.',
    );
    appendLog(
      state,
      'error',
      'ports',
      `Петля TUN + TOCTOU MkManyPorts: последовательный перебор портов в логе [${fault.stormPorts.join(', ')}]...`,
    );
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.post('/api/diagnostics/remediate', (_req, res) => {
    const fixed = remediateRulesAndPorts(state.routingRules, state.settings);
    state.routingRules = fixed.rules;
    state.settings = fixed.settings;
    appendLog(
      state,
      'info',
      'rules',
      'Исправление применено: rule-set refs>=1 удержан, путь config/phantom-direct-domains.json синхронизирован, RLock активен.',
    );
    appendLog(
      state,
      'info',
      'ports',
      'Реестр PortLease активен: выделение портов атомарно, петля TUN остановлена.',
    );
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.post('/api/diagnostics/allocate-ports', (req, res) => {
    const { count = 3, purpose = 'probe_http' } = (req.body ?? {}) as {
      count?: number;
      purpose?: 'probe_http' | 'probe_socks' | 'xray_gate';
    };
    const safeCount = Math.max(1, Math.min(8, Number(count)));
    const ownerId = `manual-lease-${Date.now().toString().slice(-4)}`;
    try {
      const alloc = allocateUniquePorts(state.portLeases, safeCount, purpose, ownerId);
      state.portLeases = alloc.nextLeases;
      appendLog(
        state,
        'info',
        'ports',
        `Выделены эксклюзивные порты [${alloc.allocated.map((a) => a.port).join(', ')}] для ${ownerId}.`,
      );
      saveStateToDisk(state);
      res.json(buildApiPayload());
    } catch (err) {
      res.status(400).json({ error: err instanceof Error ? err.message : 'Ошибка выделения портов' });
    }
  });

  app.post('/api/diagnostics/release-leases', (_req, res) => {
    state.portLeases = state.portLeases.filter(
      (l) => !l.ownerId.startsWith('manual-lease-'),
    );
    appendLog(state, 'info', 'ports', 'Временные тестовые лизы портов освобождены.');
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  const VALID_RULE_ACTIONS = new Set(['route', 'hijack-dns', 'sniff', 'reject']);

  function sanitizeRouteRule(raw: unknown, idx: number): RouteProfileRule {
    const obj = (raw && typeof raw === 'object' ? raw : {}) as Record<string, unknown>;
    const action = VALID_RULE_ACTIONS.has(String(obj.action))
      ? (String(obj.action) as RouteProfileRule['action'])
      : 'route';
    const strArr = (v: unknown): string[] | undefined =>
      Array.isArray(v) ? v.map((x) => String(x).trim()).filter(Boolean) : undefined;
    const rule: RouteProfileRule = {
      id: typeof obj.id === 'string' && obj.id.trim() ? obj.id.trim() : `rp-${Date.now()}-${idx}`,
      name: typeof obj.name === 'string' && obj.name.trim() ? obj.name.trim() : `rule-${idx + 1}`,
      action,
      outbound: typeof obj.outbound === 'string' && obj.outbound.trim() ? obj.outbound.trim() : 'proxy',
    };
    if (obj.ip_version === '4' || obj.ip_version === '6') rule.ip_version = obj.ip_version;
    if (obj.network !== undefined) rule.network = strArr(obj.network) ?? [];
    if (obj.protocol !== undefined) rule.protocol = strArr(obj.protocol) ?? [];
    if (obj.inbound !== undefined) rule.inbound = strArr(obj.inbound) ?? [];
    if (obj.domain !== undefined) rule.domain = strArr(obj.domain) ?? [];
    if (obj.domain_suffix !== undefined) rule.domain_suffix = strArr(obj.domain_suffix) ?? [];
    if (obj.domain_keyword !== undefined) rule.domain_keyword = strArr(obj.domain_keyword) ?? [];
    if (obj.domain_regex !== undefined) rule.domain_regex = strArr(obj.domain_regex) ?? [];
    if (obj.rule_set !== undefined) rule.rule_set = strArr(obj.rule_set) ?? [];
    if (obj.ip_cidr !== undefined) rule.ip_cidr = strArr(obj.ip_cidr) ?? [];
    if (typeof obj.ip_is_private === 'boolean') rule.ip_is_private = obj.ip_is_private;
    if (Array.isArray(obj.port)) {
      rule.port = obj.port.map(Number).filter((n) => Number.isInteger(n) && n >= 1 && n <= 65535);
    }
    if (obj.process_name !== undefined) rule.process_name = strArr(obj.process_name) ?? [];
    return rule;
  }

  app.put('/api/route-profiles/:id', (req, res) => {
    const id = req.params.id;
    const body = (req.body ?? {}) as Partial<RouteProfile>;
    const name = String(body.name ?? '').trim();
    if (!name) {
      res.status(400).json({ error: 'Укажите название профиля маршрутизации.' });
      return;
    }
    const finalOutbound = String(body.finalOutbound ?? 'proxy').trim() || 'proxy';
    const rules = Array.isArray(body.rules)
      ? body.rules.map((r, idx) => sanitizeRouteRule(r, idx))
      : [];
    const now = new Date().toISOString();
    const existingList = state.routeProfiles ?? [];
    const exists = existingList.some((rp) => rp.id === id);

    const updatedProfile: RouteProfile = {
      id,
      name,
      finalOutbound,
      active: body.active ?? true,
      rules,
      updatedAt: now,
    };

    state.routeProfiles = exists
      ? existingList.map((rp) => (rp.id === id ? updatedProfile : rp))
      : [...existingList, updatedProfile];

    if (updatedProfile.active) {
      state.activeRouteProfileId = id;
      state.routeProfiles = state.routeProfiles.map((rp) => ({
        ...rp,
        active: rp.id === id,
      }));
    }

    appendLog(
      state,
      'info',
      'rules',
      `Обновлены правила профиля маршрутизации «${name}» (правил: ${rules.length}, outbound по умолчанию: ${finalOutbound}).`,
    );
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.post('/api/route-profiles/:id/activate', (req, res) => {
    const id = req.params.id;
    const list = state.routeProfiles ?? [];
    const target = list.find((rp) => rp.id === id);
    if (!target) {
      res.status(404).json({ error: 'Профиль маршрутизации не найден.' });
      return;
    }
    state.activeRouteProfileId = id;
    state.routeProfiles = list.map((rp) => ({ ...rp, active: rp.id === id }));
    appendLog(state, 'info', 'rules', `Активирован профиль маршрутизации «${target.name}».`);
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.delete('/api/route-profiles/:id', (req, res) => {
    const id = req.params.id;
    const list = state.routeProfiles ?? [];
    if (list.length <= 1) {
      res.status(400).json({ error: 'Нельзя удалить единственный профиль маршрутизации.' });
      return;
    }
    const nextList = list.filter((rp) => rp.id !== id);
    if (nextList.length === list.length) {
      res.status(404).json({ error: 'Профиль маршрутизации не найден.' });
      return;
    }
    const nextActiveId =
      state.activeRouteProfileId === id ? nextList[0].id : (state.activeRouteProfileId ?? nextList[0].id);
    state.activeRouteProfileId = nextActiveId;
    state.routeProfiles = nextList.map((rp) => ({ ...rp, active: rp.id === nextActiveId }));
    appendLog(state, 'warn', 'rules', `Удалён профиль маршрутизации (${id}); активен «${nextList.find((r) => r.id === nextActiveId)?.name ?? nextActiveId}».`);
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.post('/api/state/reset-seed', (_req, res) => {
    if (runnerTimer) {
      clearTimeout(runnerTimer);
      runnerTimer = null;
    }
    activeScheduleJobId = null;
    state = createInitialSeedState();
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.use('/api', (_req, res) => {
    res.status(404).json({ error: 'API endpoint not found' });
  });

  // Background scheduler heartbeat every 5s
  setInterval(() => {
    processSchedulerTick(new Date());
  }, 5000);

  if (process.env.NODE_ENV !== 'production') {
    const vite = await createViteServer({
      server: { middlewareMode: true },
      appType: 'spa',
    });
    app.use(vite.middlewares);
  } else {
    const distPath = path.resolve(process.cwd(), 'dist');
    app.use(express.static(distPath));
    app.get('*', (_req, res) => {
      res.sendFile(path.join(distPath, 'index.html'));
    });
  }

  app.listen(PORT, '0.0.0.0', () => {
    console.log(`PHANTOM Control server listening on http://0.0.0.0:${PORT}`);
  });

  const handleShutdown = () => {
    if (pendingSaveState) {
      saveStateToDisk(pendingSaveState);
    }
    process.exit(0);
  };
  process.once('SIGINT', handleShutdown);
  process.once('SIGTERM', handleShutdown);
}

createApp();
