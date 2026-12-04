import test from 'node:test';
import assert from 'node:assert/strict';
import {
  abortPipelineCheckpoint,
  computeCheckpointProgress,
  createPipelineCheckpoint,
  pausePipelineCheckpoint,
  resumePipelineCheckpoint,
  stepPipelineCheckpoint,
} from './pipelineRunner';
import { createInitialSeedState } from './seedData';

test('ping mode can be paused mid-sweep, serialized to disk, recovered, and resumed without duplicates', () => {
  const seed = createInitialSeedState();
  const targetIds = ['addr-tr-ist-06', 'addr-jp-tok-07', 'addr-uk-lon-08'];
  let profiles = [...seed.profiles];
  let ckpt = createPipelineCheckpoint({
    runId: 'run-ping-1',
    mode: 'ping',
    targetIds,
    now: '2026-11-30T10:00:00.000Z',
  });

  // Step 1 of 3
  const step1 = stepPipelineCheckpoint(ckpt, profiles, undefined, '2026-11-30T10:00:01.000Z');
  ckpt = step1.checkpoint;
  assert.equal(step1.processedProfileId, 'addr-tr-ist-06');
  assert.ok(step1.updatedProfile);
  profiles = profiles.map((p) => (p.id === step1.updatedProfile!.id ? step1.updatedProfile! : p));
  assert.equal(
    profiles.find((p) => p.id === 'addr-tr-ist-06')?.markers.directPing.state,
    'passed',
  );

  // User clicks Pause mid-ping!
  ckpt = pausePipelineCheckpoint(ckpt, '2026-11-30T10:00:02.000Z');
  assert.equal(ckpt.status, 'paused');

  // Stepping while paused must be a no-op
  const blockedStep = stepPipelineCheckpoint(ckpt, profiles);
  assert.equal(blockedStep.processedProfileId, null);

  // Simulate JSON persistence & server restart recovery
  const persistedJson = JSON.stringify(ckpt);
  const restored = JSON.parse(persistedJson);
  assert.equal(restored.stageStates.directPing.completedIds.length, 1);
  assert.deepEqual(restored.stageStates.directPing.pendingIds, ['addr-jp-tok-07', 'addr-uk-lon-08']);

  // Resume from restored checkpoint
  ckpt = resumePipelineCheckpoint(restored, '2026-11-30T10:05:00.000Z');
  assert.equal(ckpt.status, 'running');

  const processedAfterResume: string[] = [];
  while (ckpt.status === 'running') {
    const res = stepPipelineCheckpoint(ckpt, profiles);
    ckpt = res.checkpoint;
    if (res.processedProfileId) processedAfterResume.push(res.processedProfileId);
    if (res.updatedProfile) {
      profiles = profiles.map((p) => (p.id === res.updatedProfile!.id ? res.updatedProfile! : p));
    }
  }

  assert.equal(ckpt.status, 'completed');
  // First profile was NOT re-tested after resume!
  assert.deepEqual(processedAfterResume, ['addr-jp-tok-07', 'addr-uk-lon-08']);
  assert.equal(computeCheckpointProgress(ckpt).percent, 100);
});

test('speed mode supports mid-stage pause and multi-stage pipeline advances chainRetry -> speedFloor -> serviceChecks', () => {
  const seed = createInitialSeedState();
  let profiles = [...seed.profiles];

  // Speed mode pause test
  let speedCkpt = createPipelineCheckpoint({
    runId: 'run-speed-1',
    mode: 'speed',
    targetIds: ['addr-tr-ist-06', 'addr-jp-tok-07'],
  });
  const s1 = stepPipelineCheckpoint(speedCkpt, profiles);
  speedCkpt = pausePipelineCheckpoint(s1.checkpoint);
  assert.equal(speedCkpt.status, 'paused');
  assert.equal(speedCkpt.stageStates.speedFloor.pendingIds.length, 1);

  // Full pipeline test with mixed direct/chain profiles
  let pipeCkpt = createPipelineCheckpoint({
    runId: 'run-pipe-1',
    mode: 'pipeline',
    targetIds: ['addr-pl-waw-05', 'addr-uk-lon-08'],
  });

  let guard = 0;
  while (pipeCkpt.status === 'running' && guard < 20) {
    guard += 1;
    const r = stepPipelineCheckpoint(pipeCkpt, profiles);
    pipeCkpt = r.checkpoint;
    if (r.updatedProfile) {
      profiles = profiles.map((p) => (p.id === r.updatedProfile!.id ? r.updatedProfile! : p));
    }
  }

  assert.equal(pipeCkpt.status, 'completed');
  const waw = profiles.find((p) => p.id === 'addr-pl-waw-05')!;
  const lon = profiles.find((p) => p.id === 'addr-uk-lon-08')!;
  assert.equal(waw.markers.directPing.state, 'failed');
  assert.equal(waw.markers.chainRetry.state, 'passed');
  assert.equal(waw.markers.speedFloor.state, 'failed'); // 11.2 Mbps < 15 Mbps floor
  assert.equal(lon.markers.directPing.state, 'passed');
  assert.equal(lon.markers.speedFloor.state, 'passed');
  assert.equal(lon.markers.svcAiStudio.state, 'passed');

  // Abort test
  const running = createPipelineCheckpoint({
    runId: 'run-abort',
    mode: 'ping',
    targetIds: ['addr-uk-lon-08'],
  });
  const aborted = abortPipelineCheckpoint(running);
  assert.equal(aborted.status, 'aborted');
});
