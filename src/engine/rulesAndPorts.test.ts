import test from 'node:test';
import assert from 'node:assert/strict';
import {
  allocateUniquePorts,
  diagnoseRulesAndPorts,
  releasePortsByOwner,
  remediateRulesAndPorts,
  simulateLegacyFault,
} from './rulesAndPorts';
import { createInitialSeedState } from './seedData';

test('PortLease registry prevents duplicate sequential port collisions across concurrent owners', () => {
  const seed = createInitialSeedState();
  const first = allocateUniquePorts(seed.portLeases, 3, 'probe_http', 'batch-a');
  assert.deepEqual(
    first.allocated.map((l) => l.port),
    [18083, 18084, 18085],
  );

  const second = allocateUniquePorts(first.nextLeases, 2, 'xray_gate', 'batch-b');
  assert.deepEqual(
    second.allocated.map((l) => l.port),
    [18086, 18087],
  );

  const afterRelease = releasePortsByOwner(second.nextLeases, 'batch-a');
  const reused = allocateUniquePorts(afterRelease, 1, 'probe_socks', 'batch-c');
  assert.equal(reused.allocated[0].port, 18083);
});

test('diagnoseRulesAndPorts catches PHANTOM rule drops & TUN sequential port storm and remediate fixes all issues', () => {
  const seed = createInitialSeedState();

  const healthyReport = diagnoseRulesAndPorts(seed.routingRules, seed.portLeases, seed.settings);
  assert.equal(healthyReport.healthy, true);
  assert.equal(healthyReport.sequentialPortStormDetected, false);
  assert.equal(healthyReport.droppedRulesCount, 0);

  // Inject legacy PHANTOM fault (LocalRuleSet Cleanup + path mismatch + TOCTOU ports)
  const fault = simulateLegacyFault(seed.routingRules, seed.settings);
  const brokenReport = diagnoseRulesAndPorts(fault.rules, seed.portLeases, fault.settings);
  assert.equal(brokenReport.healthy, false);
  assert.equal(brokenReport.sequentialPortStormDetected, true);
  assert.ok(brokenReport.droppedRulesCount >= 1);
  assert.ok(brokenReport.issues.some((i) => i.code === 'RULESET_CLEANUP_EVICTION'));
  assert.ok(brokenReport.issues.some((i) => i.code === 'TUN_ROUTING_LOOP_PORT_STORM'));

  // Remediate restores full health
  const fixed = remediateRulesAndPorts(fault.rules, fault.settings);
  const fixedReport = diagnoseRulesAndPorts(fixed.rules, seed.portLeases, fixed.settings);
  assert.equal(fixedReport.healthy, true);
  assert.equal(fixedReport.sequentialPortStormDetected, false);
});
