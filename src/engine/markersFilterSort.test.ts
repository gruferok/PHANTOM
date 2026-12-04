import test from 'node:test';
import assert from 'node:assert/strict';
import {
  applyCriterionMarker,
  computeComplianceScore,
  countPassedCriteria,
  DEFAULT_FILTER_CRITERIA,
  filterAndSortProfiles,
  formatProfileOrigin,
  resolveProfileOriginType,
} from './markersFilterSort';
import { createInitialSeedState } from './seedData';

test('applyCriterionMarker annotates profile markers and syncs numeric telemetry', () => {
  const seed = createInitialSeedState();
  const target = seed.profiles.find((p) => p.id === 'addr-tr-ist-06')!;
  assert.equal(target.markers.directPing.state, 'untested');

  const pinged = applyCriterionMarker(target, 'directPing', {
    state: 'passed',
    latencyMs: 88,
    measuredAt: '2026-11-30T10:00:00.000Z',
  });
  assert.equal(pinged.markers.directPing.state, 'passed');
  assert.equal(pinged.latencyMs, 88);

  const sped = applyCriterionMarker(pinged, 'speedFloor', {
    state: 'passed',
    downloadMbps: 55.4,
    uploadMbps: 19.2,
    measuredAt: '2026-11-30T10:00:05.000Z',
  });
  assert.equal(sped.markers.speedFloor.state, 'passed');
  assert.equal(sped.downloadMbps, 55.4);
  assert.equal(sped.uploadMbps, 19.2);
  assert.equal(countPassedCriteria(sped), 2);
});

test('multi-criteria filtering narrows addresses by checkmarks and thresholds', () => {
  const seed = createInitialSeedState();
  const filtered = filterAndSortProfiles(
    seed.profiles,
    {
      ...DEFAULT_FILTER_CRITERIA,
      directPing: 'passed',
      speedFloor: 'passed',
      svcAiStudio: 'passed',
      svcTelegram: 'passed',
      maxLatencyMs: 80,
      minDownloadMbps: 100,
    },
    'compliance',
    'desc',
  );

  assert.deepEqual(
    filtered.map((p) => p.id),
    ['addr-de-fra-01', 'addr-fi-hel-03'],
  );
  // Both pass 5 criteria; FRA has higher DL throughput (148.4 vs 116.0 Mbps)
  assert.ok(computeComplianceScore(filtered[0]) >= computeComplianceScore(filtered[1]));
});

test('sorting places unmeasured profiles after measured ones and respects direction', () => {
  const seed = createInitialSeedState();
  const asc = filterAndSortProfiles(
    seed.profiles,
    DEFAULT_FILTER_CRITERIA,
    'latency',
    'asc',
  );
  assert.equal(asc[0].id, 'addr-fi-hel-03'); // 39ms
  assert.equal(asc[asc.length - 1].latencyMs, null);

  const byDlDesc = filterAndSortProfiles(
    seed.profiles,
    { ...DEFAULT_FILTER_CRITERIA, minPassedCriteriaCount: 3 },
    'download',
    'desc',
  );
  assert.equal(byDlDesc[0].id, 'addr-de-fra-01'); // 148.4 Mbps
  assert.equal(byDlDesc[byDlDesc.length - 1].id, 'addr-us-nyc-04'); // 64.7 Mbps
});

test('filtering by country, sourceName and minUploadMbps narrows rows accurately', () => {
  const seed = createInitialSeedState();
  const byCountry = filterAndSortProfiles(
    seed.profiles,
    { ...DEFAULT_FILTER_CRITERIA, country: 'de' },
    'country',
    'asc',
  );
  assert.ok(byCountry.length >= 1);
  assert.ok(byCountry.every((p) => p.country.toUpperCase() === 'DE'));

  const firstSource = seed.profiles[0].sourceName;
  const bySource = filterAndSortProfiles(
    seed.profiles,
    { ...DEFAULT_FILTER_CRITERIA, sourceName: firstSource, minUploadMbps: 20 },
    'source',
    'asc',
  );
  assert.ok(bySource.every((p) => p.sourceName === firstSource && (p.uploadMbps ?? 0) >= 20));
});

test('sorting by country, source and protocol orders deterministically', () => {
  const seed = createInitialSeedState();
  const byCountry = filterAndSortProfiles(seed.profiles, DEFAULT_FILTER_CRITERIA, 'country', 'asc');
  for (let i = 1; i < byCountry.length; i += 1) {
    assert.ok(byCountry[i - 1].country.localeCompare(byCountry[i].country) <= 0);
  }
  const byProtoDesc = filterAndSortProfiles(seed.profiles, DEFAULT_FILTER_CRITERIA, 'protocol', 'desc');
  for (let i = 1; i < byProtoDesc.length; i += 1) {
    assert.ok(byProtoDesc[i - 1].protocol.localeCompare(byProtoDesc[i].protocol) >= 0);
  }
});

test('originType filtering and formatProfileOrigin clearly identify address provenance', () => {
  const seed = createInitialSeedState();
  const poolProfiles = filterAndSortProfiles(
    seed.profiles,
    { ...DEFAULT_FILTER_CRITERIA, originType: 'pool' },
    'name',
    'asc',
  );
  assert.ok(poolProfiles.length > 0);
  assert.ok(poolProfiles.every((p) => resolveProfileOriginType(p) === 'pool'));

  const sample = poolProfiles[0];
  const formatted = formatProfileOrigin(sample);
  assert.equal(formatted.type, 'pool');
  assert.equal(formatted.badge, 'Пул');
  assert.ok(formatted.sourceLabel.length > 0);
});

