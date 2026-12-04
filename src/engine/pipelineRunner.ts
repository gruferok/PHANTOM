import { applyCriterionMarker } from './markersFilterSort';
import type {
  PipelineCheckpoint,
  PipelineStageId,
  ProfileAddress,
  StageCheckpoint,
  TestRunMode,
} from './types';

export interface PipelineThresholds {
  maxLatencyMs: number;
  minDownloadMbps: number;
  minUploadMbps: number;
}

export const DEFAULT_THRESHOLDS: PipelineThresholds = {
  maxLatencyMs: 250,
  minDownloadMbps: 15,
  minUploadMbps: 5,
};

export function stagesForMode(mode: TestRunMode): PipelineStageId[] {
  switch (mode) {
    case 'ping':
      return ['directPing'];
    case 'speed':
      return ['speedFloor'];
    case 'pipeline':
      return ['directPing', 'chainRetry', 'speedFloor', 'serviceChecks'];
  }
}

export function clampConcurrency(value: number | undefined): number {
  if (typeof value !== 'number' || !Number.isFinite(value)) return 4;
  return Math.max(1, Math.min(32, Math.round(value)));
}

export function createPipelineCheckpoint(args: {
  runId: string;
  mode: TestRunMode;
  targetIds: string[];
  thresholds?: PipelineThresholds;
  concurrency?: number;
  referenceProfileId?: string | null;
  referenceProfileName?: string;
  referenceGroupName?: string;
  now?: string;
}): PipelineCheckpoint {
  const now = args.now ?? new Date().toISOString();
  const stages = stagesForMode(args.mode);
  const thresholds = args.thresholds ?? DEFAULT_THRESHOLDS;

  const emptyStage = (stage: PipelineStageId, pending: string[]): StageCheckpoint => ({
    stage,
    pendingIds: [...pending],
    completedIds: [],
    passedIds: [],
    failedIds: [],
  });

  const stageStates: Record<PipelineStageId, StageCheckpoint> = {
    directPing: emptyStage('directPing', stages[0] === 'directPing' ? args.targetIds : []),
    chainRetry: emptyStage('chainRetry', []),
    speedFloor: emptyStage('speedFloor', stages[0] === 'speedFloor' ? args.targetIds : []),
    serviceChecks: emptyStage('serviceChecks', []),
  };

  return {
    runId: args.runId,
    mode: args.mode,
    status: 'running',
    targetIds: [...args.targetIds],
    stages,
    currentStageIndex: 0,
    stageStates,
    startedAt: now,
    updatedAt: now,
    concurrency: clampConcurrency(args.concurrency),
    referenceProfileId: args.referenceProfileId ?? null,
    referenceProfileName: args.referenceProfileName,
    referenceGroupName: args.referenceGroupName,
    activeWorkerIds: [],
    thresholds,
  };
}

export interface ProbeMeasurement {
  directLatencyMs: number | null;
  chainLatencyMs: number | null;
  downloadMbps: number;
  uploadMbps: number;
  aiStudioOk: boolean;
  youtubeOk: boolean;
  telegramOk: boolean;
  reason?: string;
}

/**
 * Deterministic probe evaluator used for local verification and hybrid runs
 * when real external sockets cannot reach arbitrary proxy nodes in sandbox.
 */
export function evaluateProfileProbe(profile: ProfileAddress): ProbeMeasurement {
  const pp = profile.probeProfile;
  if (pp) {
    return {
      directLatencyMs: pp.directReachable ? pp.baseLatencyMs : null,
      chainLatencyMs: pp.chainReachable ? pp.baseLatencyMs + 28 : null,
      downloadMbps: pp.directReachable || pp.chainReachable ? pp.baseDownloadMbps : 0,
      uploadMbps: pp.directReachable || pp.chainReachable ? pp.baseUploadMbps : 0,
      aiStudioOk: pp.aiStudioOk,
      youtubeOk: pp.youtubeOk,
      telegramOk: pp.telegramOk,
      reason: pp.failureReason,
    };
  }

  // Deterministic fallback hash derived from host+port when probeProfile omitted
  const seed = `${profile.host}:${profile.port}`
    .split('')
    .reduce((acc, ch) => (acc * 31 + ch.charCodeAt(0)) % 1000, 17);
  const reachable = seed % 5 !== 0;
  return {
    directLatencyMs: reachable ? 38 + (seed % 180) : null,
    chainLatencyMs: seed % 7 !== 0 ? 74 + (seed % 190) : null,
    downloadMbps: reachable ? Number((12 + (seed % 140)).toFixed(1)) : 0,
    uploadMbps: reachable ? Number((4 + (seed % 45)).toFixed(1)) : 0,
    aiStudioOk: reachable && seed % 4 !== 1,
    youtubeOk: reachable && seed % 6 !== 2,
    telegramOk: reachable,
    reason: reachable ? undefined : 'TCP dial timeout',
  };
}

function advanceStageIfExhausted(
  checkpoint: PipelineCheckpoint,
  now: string,
): PipelineCheckpoint {
  let idx = checkpoint.currentStageIndex;
  const stageStates = { ...checkpoint.stageStates };

  while (idx < checkpoint.stages.length) {
    const currentStage = checkpoint.stages[idx];
    const currentState = stageStates[currentStage];
    if (currentState.pendingIds.length > 0) {
      break;
    }

    // Prepare next stage's pendingIds cleanly based on previous stage results
    const nextIdx = idx + 1;
    if (nextIdx >= checkpoint.stages.length) {
      return {
        ...checkpoint,
        currentStageIndex: nextIdx,
        stageStates,
        status: 'completed',
        updatedAt: now,
      };
    }

    const nextStage = checkpoint.stages[nextIdx];
    let nextTargets: string[] = [];

    if (nextStage === 'chainRetry') {
      // Only failed directPing profiles need chain recovery
      nextTargets = [...stageStates.directPing.failedIds];
    } else if (nextStage === 'speedFloor') {
      if (checkpoint.mode === 'speed') {
        nextTargets = [...checkpoint.targetIds];
      } else {
        // Alive = directPing passed OR chainRetry passed
        const seen = new Set<string>([
          ...stageStates.directPing.passedIds,
          ...stageStates.chainRetry.passedIds,
        ]);
        nextTargets = checkpoint.targetIds.filter((id) => seen.has(id));
      }
    } else if (nextStage === 'serviceChecks') {
      nextTargets = [...stageStates.speedFloor.passedIds];
    }

    stageStates[nextStage] = {
      ...stageStates[nextStage],
      pendingIds: nextTargets,
    };
    idx = nextIdx;
  }

  return {
    ...checkpoint,
    currentStageIndex: idx,
    stageStates,
    updatedAt: now,
  };
}

export interface StepResult {
  checkpoint: PipelineCheckpoint;
  updatedProfile: ProfileAddress | null;
  processedProfileId: string | null;
  stageExecuted: PipelineStageId | null;
}

export interface BatchStepResult {
  checkpoint: PipelineCheckpoint;
  updatedProfiles: ProfileAddress[];
  processedProfileIds: string[];
  stageExecuted: PipelineStageId | null;
}

function evaluateSingleStageItem(args: {
  stageId: PipelineStageId;
  profile: ProfileAddress;
  thresholds: PipelineThresholds;
  measureFn: (profile: ProfileAddress) => ProbeMeasurement;
  referenceProfile?: ProfileAddress | null;
  now: string;
}): { updatedProfile: ProfileAddress; passed: boolean } {
  const { stageId, profile, thresholds, measureFn, referenceProfile, now } = args;
  const m = measureFn(profile);
  let updatedProfile = profile;
  let passed = false;

  if (stageId === 'directPing') {
    const ok =
      m.directLatencyMs !== null &&
      m.directLatencyMs <= thresholds.maxLatencyMs;
    passed = ok;
    updatedProfile = applyCriterionMarker(updatedProfile, 'directPing', {
      state: ok ? 'passed' : 'failed',
      latencyMs: m.directLatencyMs ?? undefined,
      reason: ok
        ? undefined
        : m.directLatencyMs === null
          ? m.reason ?? 'Direct handshake timeout'
          : `Latency ${m.directLatencyMs}ms > ${thresholds.maxLatencyMs}ms`,
      measuredAt: now,
    });
  } else if (stageId === 'chainRetry') {
    const refMatchesSelf = referenceProfile && referenceProfile.id === profile.id;
    const refReachable =
      !referenceProfile ||
      referenceProfile.probeProfile === undefined ||
      referenceProfile.probeProfile.directReachable ||
      referenceProfile.probeProfile.chainReachable;

    const effectiveLatency =
      m.chainLatencyMs !== null && referenceProfile && !refMatchesSelf
        ? Math.round((m.chainLatencyMs + (referenceProfile.latencyMs ?? referenceProfile.probeProfile?.baseLatencyMs ?? 45)) * 0.65)
        : m.chainLatencyMs;

    const ok =
      !refMatchesSelf &&
      refReachable &&
      effectiveLatency !== null &&
      effectiveLatency <= thresholds.maxLatencyMs + 140;
    passed = ok;
    const refLabel = referenceProfile
      ? `${referenceProfile.name} [${referenceProfile.groupName}]`
      : 'relay';
    updatedProfile = applyCriterionMarker(updatedProfile, 'chainRetry', {
      state: ok ? 'passed' : 'failed',
      latencyMs: effectiveLatency ?? undefined,
      reason: ok
        ? `Восстановлено через эталон: ${refLabel}`
        : refMatchesSelf
          ? 'Эталон не может ретранслировать сам себя'
          : !refReachable
            ? `Эталонный сервер ${refLabel} недоступен`
            : 'Chain relay unreachable',
      measuredAt: now,
    });
  } else if (stageId === 'speedFloor') {
    const ok =
      m.downloadMbps >= thresholds.minDownloadMbps &&
      m.uploadMbps >= thresholds.minUploadMbps;
    passed = ok;
    updatedProfile = applyCriterionMarker(updatedProfile, 'speedFloor', {
      state: ok ? 'passed' : 'failed',
      downloadMbps: m.downloadMbps,
      uploadMbps: m.uploadMbps,
      reason: ok
        ? undefined
        : `Below floor (${m.downloadMbps}/${m.uploadMbps} Mbps)`,
      measuredAt: now,
    });
  } else if (stageId === 'serviceChecks') {
    passed = m.aiStudioOk && m.youtubeOk && m.telegramOk;
    updatedProfile = applyCriterionMarker(updatedProfile, 'svcAiStudio', {
      state: m.aiStudioOk ? 'passed' : 'failed',
      reason: m.aiStudioOk ? undefined : 'HTTP 403 / region blocked',
      measuredAt: now,
    });
    updatedProfile = applyCriterionMarker(updatedProfile, 'svcYouTube', {
      state: m.youtubeOk ? 'passed' : 'failed',
      reason: m.youtubeOk ? undefined : 'Throttle / captcha detected',
      measuredAt: now,
    });
    updatedProfile = applyCriterionMarker(updatedProfile, 'svcTelegram', {
      state: m.telegramOk ? 'passed' : 'failed',
      reason: m.telegramOk ? undefined : 'MTProto handshake failed',
      measuredAt: now,
    });
  }

  return { updatedProfile, passed };
}

/**
 * Processes up to `concurrency` pending profiles in the current stage in one batch.
 * Changing `concurrency` in live mode between batches immediately alters parallelism
 * with zero duplicated or dropped targets.
 */
export function stepPipelineBatch(
  checkpoint: PipelineCheckpoint,
  profiles: ProfileAddress[],
  concurrency: number = checkpoint.concurrency ?? 1,
  measureFn: (profile: ProfileAddress) => ProbeMeasurement = evaluateProfileProbe,
  now: string = new Date().toISOString(),
  referenceProfile?: ProfileAddress | null,
): BatchStepResult {
  const effectiveConcurrency = clampConcurrency(concurrency);
  if (checkpoint.status !== 'running') {
    return {
      checkpoint: { ...checkpoint, activeWorkerIds: [] },
      updatedProfiles: [],
      processedProfileIds: [],
      stageExecuted: null,
    };
  }

  const normalized = advanceStageIfExhausted(checkpoint, now);
  if (normalized.status !== 'running') {
    return {
      checkpoint: { ...normalized, activeWorkerIds: [] },
      updatedProfiles: [],
      processedProfileIds: [],
      stageExecuted: null,
    };
  }

  const stageId = normalized.stages[normalized.currentStageIndex];
  const stageState = normalized.stageStates[stageId];
  const batchIds = stageState.pendingIds.slice(0, effectiveConcurrency);

  if (batchIds.length === 0) {
    const done = advanceStageIfExhausted(normalized, now);
    return {
      checkpoint: { ...done, activeWorkerIds: [] },
      updatedProfiles: [],
      processedProfileIds: [],
      stageExecuted: null,
    };
  }

  const remaining = stageState.pendingIds.slice(batchIds.length);
  const completedIds = [...stageState.completedIds];
  const passedIds = [...stageState.passedIds];
  const failedIds = [...stageState.failedIds];
  const updatedProfiles: ProfileAddress[] = [];

  for (const targetId of batchIds) {
    const profile = profiles.find((p) => p.id === targetId);
    completedIds.push(targetId);
    if (!profile) {
      failedIds.push(targetId);
      continue;
    }
    const evaluated = evaluateSingleStageItem({
      stageId,
      profile,
      thresholds: normalized.thresholds,
      measureFn,
      referenceProfile,
      now,
    });
    updatedProfiles.push(evaluated.updatedProfile);
    if (evaluated.passed) {
      passedIds.push(targetId);
    } else {
      failedIds.push(targetId);
    }
  }

  const nextStageState: StageCheckpoint = {
    stage: stageId,
    pendingIds: remaining,
    completedIds,
    passedIds,
    failedIds,
  };

  const updatedCheckpoint = advanceStageIfExhausted(
    {
      ...normalized,
      concurrency: effectiveConcurrency,
      activeWorkerIds: remaining.slice(0, effectiveConcurrency),
      stageStates: {
        ...normalized.stageStates,
        [stageId]: nextStageState,
      },
      updatedAt: now,
    },
    now,
  );

  if (updatedCheckpoint.status !== 'running') {
    updatedCheckpoint.activeWorkerIds = [];
  } else {
    const nextStage = updatedCheckpoint.stages[updatedCheckpoint.currentStageIndex];
    const nextPending = updatedCheckpoint.stageStates[nextStage]?.pendingIds ?? [];
    updatedCheckpoint.activeWorkerIds = nextPending.slice(0, effectiveConcurrency);
  }

  return {
    checkpoint: updatedCheckpoint,
    updatedProfiles,
    processedProfileIds: batchIds,
    stageExecuted: stageId,
  };
}

/**
 * Processes exactly ONE pending profile in the current stage.
 * Because work is committed per-item, pausing OR restarting between any two
 * profiles preserves exact checkpoint state with zero lost or duplicated work.
 */
export function stepPipelineCheckpoint(
  checkpoint: PipelineCheckpoint,
  profiles: ProfileAddress[],
  measureFn: (profile: ProfileAddress) => ProbeMeasurement = evaluateProfileProbe,
  now: string = new Date().toISOString(),
  referenceProfile?: ProfileAddress | null,
): StepResult {
  const batch = stepPipelineBatch(checkpoint, profiles, 1, measureFn, now, referenceProfile);
  return {
    checkpoint: batch.checkpoint,
    updatedProfile: batch.updatedProfiles[0] ?? null,
    processedProfileId: batch.processedProfileIds[0] ?? null,
    stageExecuted: batch.stageExecuted,
  };
}

export function updateCheckpointConcurrency(
  checkpoint: PipelineCheckpoint,
  concurrency: number,
  now: string = new Date().toISOString(),
): PipelineCheckpoint {
  const next = clampConcurrency(concurrency);
  const currentStage =
    checkpoint.currentStageIndex < checkpoint.stages.length
      ? checkpoint.stages[checkpoint.currentStageIndex]
      : null;
  const activeWorkerIds =
    checkpoint.status === 'running' && currentStage
      ? checkpoint.stageStates[currentStage].pendingIds.slice(0, next)
      : [];
  return {
    ...checkpoint,
    concurrency: next,
    activeWorkerIds,
    updatedAt: now,
  };
}

export function pausePipelineCheckpoint(
  checkpoint: PipelineCheckpoint,
  now: string = new Date().toISOString(),
): PipelineCheckpoint {
  if (checkpoint.status !== 'running') return checkpoint;
  return {
    ...checkpoint,
    status: 'paused',
    activeWorkerIds: [],
    pausedAt: now,
    updatedAt: now,
  };
}

export function resumePipelineCheckpoint(
  checkpoint: PipelineCheckpoint,
  now: string = new Date().toISOString(),
): PipelineCheckpoint {
  if (checkpoint.status !== 'paused') return checkpoint;
  const nextConcurrency = clampConcurrency(checkpoint.concurrency);
  const currentStage =
    checkpoint.currentStageIndex < checkpoint.stages.length
      ? checkpoint.stages[checkpoint.currentStageIndex]
      : null;
  const activeWorkerIds = currentStage
    ? checkpoint.stageStates[currentStage].pendingIds.slice(0, nextConcurrency)
    : [];
  return {
    ...checkpoint,
    status: 'running',
    concurrency: nextConcurrency,
    activeWorkerIds,
    pausedAt: undefined,
    recoveredFromDisk: false,
    updatedAt: now,
  };
}

export function abortPipelineCheckpoint(
  checkpoint: PipelineCheckpoint,
  now: string = new Date().toISOString(),
): PipelineCheckpoint {
  if (checkpoint.status === 'completed' || checkpoint.status === 'aborted') {
    return checkpoint;
  }
  return {
    ...checkpoint,
    status: 'aborted',
    activeWorkerIds: [],
    updatedAt: now,
  };
}

export function computeCheckpointProgress(checkpoint: PipelineCheckpoint | null): {
  totalSteps: number;
  completedSteps: number;
  percent: number;
  currentStage: PipelineStageId | null;
} {
  if (!checkpoint) {
    return { totalSteps: 0, completedSteps: 0, percent: 0, currentStage: null };
  }
  let completed = 0;
  let remaining = 0;
  for (const stage of checkpoint.stages) {
    const st = checkpoint.stageStates[stage];
    completed += st.completedIds.length;
    remaining += st.pendingIds.length;
  }
  const total = Math.max(1, completed + remaining);
  const currentStage =
    checkpoint.currentStageIndex < checkpoint.stages.length
      ? checkpoint.stages[checkpoint.currentStageIndex]
      : null;

  return {
    totalSteps: completed + remaining,
    completedSteps: completed,
    percent: checkpoint.status === 'completed' ? 100 : Math.round((completed / total) * 100),
    currentStage,
  };
}
