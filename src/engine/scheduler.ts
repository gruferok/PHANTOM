import type { ScheduleJob } from './types';

function parseHHMM(raw: string): { hours: number; minutes: number } | null {
  const m = /^(\d{1,2}):(\d{2})$/.exec(raw.trim());
  if (!m) return null;
  const hours = Number(m[1]);
  const minutes = Number(m[2]);
  if (hours < 0 || hours > 23 || minutes < 0 || minutes > 59) return null;
  return { hours, minutes };
}

export function computeNextDueAt(job: ScheduleJob, now: Date = new Date()): string | null {
  if (!job.enabled) return null;

  if (job.cadence === 'interval') {
    const mins = Math.max(1, job.intervalMinutes || 60);
    const baseMs = job.lastRunAt ? new Date(job.lastRunAt).getTime() : now.getTime();
    if (!job.lastRunAt) {
      return new Date(now.getTime() + mins * 60_000).toISOString();
    }
    return new Date(baseMs + mins * 60_000).toISOString();
  }

  const parsed = parseHHMM(job.dailyTimeHHMM) ?? { hours: 4, minutes: 0 };
  const candidate = new Date(now);
  candidate.setHours(parsed.hours, parsed.minutes, 0, 0);

  if (job.lastRunAt) {
    const last = new Date(job.lastRunAt);
    const sameDayAlreadyRan =
      last.getFullYear() === candidate.getFullYear() &&
      last.getMonth() === candidate.getMonth() &&
      last.getDate() === candidate.getDate() &&
      last.getTime() >= candidate.getTime();

    if (sameDayAlreadyRan || candidate.getTime() <= now.getTime()) {
      candidate.setDate(candidate.getDate() + 1);
    }
  } else if (candidate.getTime() <= now.getTime()) {
    candidate.setDate(candidate.getDate() + 1);
  }

  return candidate.toISOString();
}

export function isScheduleJobDue(job: ScheduleJob, now: Date = new Date()): boolean {
  if (!job.enabled) return false;
  if (job.queuedSince) return true; // queued jobs execute immediately once lock frees

  if (job.cadence === 'interval') {
    const mins = Math.max(1, job.intervalMinutes || 60);
    if (!job.lastRunAt) {
      if (!job.nextDueAt) return true;
      return now.getTime() >= new Date(job.nextDueAt).getTime();
    }
    const elapsedMs = now.getTime() - new Date(job.lastRunAt).getTime();
    return elapsedMs >= mins * 60_000;
  }

  const parsed = parseHHMM(job.dailyTimeHHMM);
  if (!parsed) return false;

  const todayTarget = new Date(now);
  todayTarget.setHours(parsed.hours, parsed.minutes, 0, 0);

  if (now.getTime() < todayTarget.getTime()) {
    return false;
  }
  if (!job.lastRunAt) {
    return true;
  }
  // Missed-window catch-up: if lastRunAt was before today's scheduled trigger, it is due!
  return new Date(job.lastRunAt).getTime() < todayTarget.getTime();
}

export interface SchedulerEvaluation {
  updatedJobs: ScheduleJob[];
  dispatchedJobId: string | null;
  queuedJobIds: string[];
  skippedJobIds: string[];
  changed: boolean;
}

/**
 * Unlike PHANTOM's check_group_rechecks / check_group_auto_updates, which
 * aborted on busy locks AND stamped lastRun = now prematurely, this evaluator:
 * 1) Never updates lastRunAt until an actual run completes;
 * 2) Queues due jobs when runnerBusy is true (collisionPolicy = 'queue') so they
 *    fire immediately on the next tick after the active sweep finishes.
 */
export function evaluateSchedules(
  jobs: ScheduleJob[],
  runnerBusy: boolean,
  now: Date = new Date(),
): SchedulerEvaluation {
  const nowIso = now.toISOString();
  let dispatchedJobId: string | null = null;
  const queuedJobIds: string[] = [];
  const skippedJobIds: string[] = [];
  let changed = false;

  // Prioritize already-queued jobs first, then pool updates, then pipeline rechecks
  const ordered = [...jobs].sort((a, b) => {
    if (Boolean(a.queuedSince) !== Boolean(b.queuedSince)) {
      return a.queuedSince ? -1 : 1;
    }
    if (a.kind !== b.kind) {
      return a.kind === 'pool_update' ? -1 : 1;
    }
    return a.name.localeCompare(b.name);
  });

  const busyAfterDispatch = new Set<string>();
  const updates = new Map<string, ScheduleJob>();

  for (const job of ordered) {
    const due = isScheduleJobDue(job, now);
    if (!due) {
      const computedNext = job.nextDueAt ?? computeNextDueAt(job, now);
      if (computedNext !== job.nextDueAt) {
        changed = true;
        updates.set(job.id, {
          ...job,
          nextDueAt: computedNext,
        });
      } else {
        updates.set(job.id, job);
      }
      continue;
    }

    const currentlyBusy = runnerBusy || busyAfterDispatch.size > 0;
    if (currentlyBusy) {
      if (job.collisionPolicy === 'queue') {
        queuedJobIds.push(job.id);
        if (job.lastStatus !== 'queued' || !job.queuedSince) {
          changed = true;
        }
        updates.set(job.id, {
          ...job,
          lastStatus: 'queued',
          queuedSince: job.queuedSince ?? nowIso,
          lastAttemptAt: job.queuedSince ? job.lastAttemptAt : nowIso,
        });
      } else {
        skippedJobIds.push(job.id);
        changed = true;
        updates.set(job.id, {
          ...job,
          lastAttemptAt: nowIso,
        });
      }
      continue;
    }

    dispatchedJobId = job.id;
    busyAfterDispatch.add(job.id);
    changed = true;
    updates.set(job.id, {
      ...job,
      queuedSince: null,
      lastAttemptAt: nowIso,
    });
  }

  return {
    updatedJobs: jobs.map((j) => updates.get(j.id) ?? j),
    dispatchedJobId,
    queuedJobIds,
    skippedJobIds,
    changed,
  };
}

export function markScheduleCompleted(
  job: ScheduleJob,
  success: boolean,
  errorMessage?: string,
  now: Date = new Date(),
): ScheduleJob {
  const nowIso = now.toISOString();
  if (!success) {
    // Do NOT advance lastRunAt on failure so missed-window / retry remains eligible
    return {
      ...job,
      lastAttemptAt: nowIso,
      lastStatus: 'failed',
      lastError: errorMessage ?? 'Execution failed',
      queuedSince: null,
    };
  }

  const updated: ScheduleJob = {
    ...job,
    lastRunAt: nowIso,
    lastAttemptAt: nowIso,
    lastStatus: 'success',
    lastError: undefined,
    queuedSince: null,
    nextDueAt: null,
  };
  updated.nextDueAt = computeNextDueAt(updated, now);
  return updated;
}
