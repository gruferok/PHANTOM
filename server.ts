import fs from 'node:fs';
import path from 'node:path';
import express from 'express';
import { createServer as createViteServer } from 'vite';
import { createEmptyMarkers } from './src/engine/markersFilterSort';
import { PHANTOM_AUDIT_FINDINGS } from './src/engine/phantomRepoFindings';
import {
  abortPipelineCheckpoint,
  computeCheckpointProgress,
  createPipelineCheckpoint,
  DEFAULT_THRESHOLDS,
  pausePipelineCheckpoint,
  resumePipelineCheckpoint,
  stepPipelineCheckpoint,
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
import type {
  DiagnosticLogEntry,
  PersistedState,
  PipelineCheckpoint,
  PoolSource,
  ProfileAddress,
  ProtocolType,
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

function loadStateFromDisk(): PersistedState {
  ensureDataDir();
  if (!fs.existsSync(STATE_FILE)) {
    const seed = createInitialSeedState();
    saveStateToDisk(seed);
    return seed;
  }
  try {
    const raw = fs.readFileSync(STATE_FILE, 'utf-8');
    const parsed = JSON.parse(raw) as PersistedState;
    if (parsed.checkpoint && (parsed.checkpoint.status === 'running' || parsed.checkpoint.status === 'paused')) {
      const wasRunning = parsed.checkpoint.status === 'running';
      parsed.checkpoint = {
        ...parsed.checkpoint,
        status: 'paused',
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

function saveStateToDisk(state: PersistedState): void {
  ensureDataDir();
  const tmpFile = `${STATE_FILE}.tmp`;
  fs.writeFileSync(tmpFile, JSON.stringify(state, null, 2), 'utf-8');
  fs.renameSync(tmpFile, STATE_FILE);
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

function runOnePipelineTick(): void {
  if (!state.checkpoint || state.checkpoint.status !== 'running') {
    return;
  }

  const stepOwnerId = `probe-${state.checkpoint.runId}`;
  if (state.settings.useFixedPortLease) {
    try {
      const alloc = allocateUniquePorts(state.portLeases, 1, 'probe_http', stepOwnerId);
      state.portLeases = alloc.nextLeases;
    } catch (err) {
      appendLog(state, 'error', 'ports', err instanceof Error ? err.message : 'Port lease error');
    }
  }

  const result = stepPipelineCheckpoint(state.checkpoint, state.profiles);
  state.checkpoint = result.checkpoint;

  if (result.updatedProfile) {
    state.profiles = state.profiles.map((p) =>
      p.id === result.updatedProfile!.id ? result.updatedProfile! : p,
    );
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
      `Прогон ${state.checkpoint.mode} завершён: обработано ${progress.completedSteps} шагов.`,
    );
    finishActiveScheduleIfAny(true);
    saveStateToDisk(state);
    // Check immediately if a queued schedule was waiting for this run to complete
    processSchedulerTick();
    return;
  }

  saveStateToDisk(state);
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

  activeScheduleJobId = args.scheduleJobId ?? null;
  state.checkpoint = createPipelineCheckpoint({
    runId: `run-${Date.now()}`,
    mode: args.mode,
    targetIds: targets,
    thresholds: args.thresholds ?? DEFAULT_THRESHOLDS,
  });

  appendLog(
    state,
    'info',
    'pipeline',
    `Запущен режим "${args.mode}" для ${targets.length} адресов (чекпоинты включены).`,
  );
  saveStateToDisk(state);
  scheduleNextStep();
  return { ok: true };
}

function executePoolRefresh(sourceIds?: string[]): { addedCount: number; updatedSources: number } {
  const now = new Date().toISOString();
  let addedCount = 0;
  let updatedSources = 0;

  state.poolSources = state.poolSources.map((src) => {
    if (!src.enabled || (sourceIds && !sourceIds.includes(src.id))) {
      return src;
    }
    updatedSources += 1;
    return {
      ...src,
      lastRefreshAt: now,
      lastStatus: 'ok',
      errorMessage: undefined,
    };
  });

  // Add a fresh realistic node on manual/scheduled pool sync if pool has < 12 profiles
  if (state.profiles.length < 12) {
    const idx = state.profiles.length + 1;
    const id = `addr-pool-sync-${idx}`;
    if (!state.profiles.some((p) => p.id === id)) {
      const candidateHosts: Array<{
        name: string;
        protocol: ProtocolType;
        host: string;
        port: number;
        country: string;
        sourceName: string;
        lat: number;
        dl: number;
        ul: number;
      }> = [
        {
          name: `SGP-Edge-${idx} · VLESS`,
          protocol: 'vless',
          host: `sg-node-${idx}.apac-relay.net`,
          port: 443,
          country: 'SG',
          sourceName: 'EU Core Feed',
          lat: 142,
          dl: 84.5,
          ul: 28.4,
        },
        {
          name: `ZRH-Swiss-${idx} · Hy2`,
          protocol: 'hysteria2',
          host: `ch-zrh-${idx}.alpine-gw.ch`,
          port: 8443,
          country: 'CH',
          sourceName: 'Nordic Pool',
          lat: 51,
          dl: 129.0,
          ul: 46.2,
        },
        {
          name: `CA-Tor-${idx} · Trojan`,
          protocol: 'trojan',
          host: `ca-tor-${idx}.maple-node.ca`,
          port: 443,
          country: 'CA',
          sourceName: 'US Verified Pool',
          lat: 126,
          dl: 71.8,
          ul: 21.5,
        },
      ];
      const pick = candidateHosts[(idx - 1) % candidateHosts.length];
      const newProfile: ProfileAddress = {
        id,
        name: pick.name,
        protocol: pick.protocol,
        host: pick.host,
        port: pick.port,
        country: pick.country,
        groupId: 'grp-pool',
        groupName: 'PHANTOM · Pool',
        sourceName: pick.sourceName,
        latencyMs: null,
        downloadMbps: null,
        uploadMbps: null,
        markers: createEmptyMarkers(),
        probeProfile: {
          baseLatencyMs: pick.lat,
          baseDownloadMbps: pick.dl,
          baseUploadMbps: pick.ul,
          directReachable: true,
          chainReachable: true,
          aiStudioOk: true,
          youtubeOk: true,
          telegramOk: true,
        },
        updatedAt: now,
      };
      state.profiles = [...state.profiles, newProfile];
      addedCount = 1;
    }
  }

  appendLog(
    state,
    'info',
    'pool',
    `Обновление пула: опрошено источников ${updatedSources}, добавлено новых адресов: ${addedCount}.`,
  );
  saveStateToDisk(state);
  return { addedCount, updatedSources };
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

  if (job.kind === 'pool_update') {
    const refresh = executePoolRefresh();
    if (job.runPipelineAfterPoolUpdate) {
      const updatedTargets =
        job.targetGroupId === 'all'
          ? state.profiles.map((p) => p.id)
          : state.profiles.filter((p) => p.groupId === job.targetGroupId).map((p) => p.id);
      const started = startPipelineRun({
        mode: 'pipeline',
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
        `Расписание "${job.name}": пул обновлён (+${refresh.addedCount}), запущен автотест пайплайна.`,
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
    mode: 'pipeline',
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
    `Запущена плановая проверка "${job.name}" (${targetIds.length} адресов).`,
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
  } else {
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
      groupId: body.groupId || 'grp-pool',
      groupName: body.groupName || 'PHANTOM · Pool',
      sourceName: body.sourceName || 'Manual Import',
      latencyMs: null,
      downloadMbps: null,
      uploadMbps: null,
      markers: createEmptyMarkers(),
      updatedAt: now,
    };
    state.profiles = [created, ...state.profiles];
    appendLog(state, 'info', 'pool', `Добавлен адрес ${name} (${host}:${port}).`);
    saveStateToDisk(state);
    res.json(buildApiPayload());
  });

  app.delete('/api/profiles/:id', (req, res) => {
    const id = req.params.id;
    state.profiles = state.profiles.filter((p) => p.id !== id);
    saveStateToDisk(state);
    res.json(buildApiPayload());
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
    state.checkpoint = resumePipelineCheckpoint(state.checkpoint);
    appendLog(
      state,
      'info',
      'pipeline',
      `Возобновлён прогон ${state.checkpoint.mode} с сохранённой позиции.`,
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

  app.post('/api/pool/refresh', (_req, res) => {
    executePoolRefresh();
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
}

createApp();
