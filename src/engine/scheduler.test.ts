import test from 'node:test';
import assert from 'node:assert/strict';
import {
  computeNextDueAt,
  evaluateSchedules,
  isScheduleJobDue,
  markScheduleCompleted,
} from './scheduler';
import type { ScheduleJob } from './types';

function makeJob(overrides: Partial<ScheduleJob> = {}): ScheduleJob {
  return {
    id: 'job-1',
    name: 'Test Job',
    kind: 'pool_update',
    enabled: true,
    cadence: 'interval',
    intervalMinutes: 60,
    dailyTimeHHMM: '04:00',
    targetGroupId: 'grp-pool',
    runPipelineAfterPoolUpdate: true,
    collisionPolicy: 'queue',
    lastRunAt: '2026-11-30T08:00:00.000Z',
    lastAttemptAt: '2026-11-30T08:00:00.000Z',
    lastStatus: 'success',
    queuedSince: null,
    nextDueAt: '2026-11-30T09:00:00.000Z',
    ...overrides,
  };
}

test('collisionPolicy=queue preserves due job without prematurely advancing lastRunAt', () => {
  const job = makeJob();
  const now = new Date('2026-11-30T09:05:00.000Z');

  // Runner is busy -> must queue, NOT drop or overwrite lastRunAt
  const evalBusy = evaluateSchedules([job], true, now);
  assert.equal(evalBusy.dispatchedJobId, null);
  assert.deepEqual(evalBusy.queuedJobIds, ['job-1']);
  assert.equal(evalBusy.updatedJobs[0].lastStatus, 'queued');
  assert.equal(evalBusy.updatedJobs[0].lastRunAt, '2026-11-30T08:00:00.000Z');
  assert.ok(evalBusy.updatedJobs[0].queuedSince);

  // Runner becomes idle -> queued job dispatches immediately
  const evalIdle = evaluateSchedules(
    evalBusy.updatedJobs,
    false,
    new Date('2026-11-30T09:06:00.000Z'),
  );
  assert.equal(evalIdle.dispatchedJobId, 'job-1');
  assert.equal(evalIdle.updatedJobs[0].queuedSince, null);
});

test('daily schedule supports missed-window catch-up and failed run does not stamp lastRunAt', () => {
  const dailyJob = makeJob({
    id: 'daily-1',
    cadence: 'daily',
    dailyTimeHHMM: '04:30',
    lastRunAt: '2026-11-29T04:30:05.000Z',
  });

  // At 06:15 local time, 04:30 today was missed -> must be due
  const morning = new Date(2026, 10, 30, 6, 15, 0);
  dailyJob.lastRunAt = new Date(2026, 10, 29, 4, 30, 5).toISOString();
  assert.equal(isScheduleJobDue(dailyJob, morning), true);

  // If execution fails, lastRunAt stays on yesterday so retry remains eligible
  const failed = markScheduleCompleted(dailyJob, false, 'HTTP 502', morning);
  assert.equal(failed.lastStatus, 'failed');
  assert.equal(failed.lastRunAt, dailyJob.lastRunAt);

  // After success today, nextDueAt moves to tomorrow 04:30
  const succeeded = markScheduleCompleted(dailyJob, true, undefined, morning);
  assert.equal(succeeded.lastStatus, 'success');
  assert.equal(isScheduleJobDue(succeeded, new Date(2026, 10, 30, 7, 0, 0)), false);
  const next = computeNextDueAt(succeeded, new Date(2026, 10, 30, 7, 0, 0));
  assert.ok(next);
  assert.equal(new Date(next).getDate(), 1); // Dec 1

  // Idle tick when no job is due must report changed=false so server skips redundant disk writes
  const idleEval = evaluateSchedules([succeeded], false, new Date(2026, 10, 30, 7, 5, 0));
  assert.equal(idleEval.dispatchedJobId, null);
  assert.equal(idleEval.changed, false);
});
