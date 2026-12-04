import type {
  AddressFilterCriteria,
  CriterionKey,
  MarkerState,
  OriginType,
  ProfileAddress,
  ProfileMarkers,
  SortDirection,
  SortField,
  TriFilter,
} from './types';

export const CRITERION_KEYS: CriterionKey[] = [
  'directPing',
  'chainRetry',
  'speedFloor',
  'svcAiStudio',
  'svcYouTube',
  'svcTelegram',
];

export const DEFAULT_FILTER_CRITERIA: AddressFilterCriteria = {
  search: '',
  protocol: 'all',
  groupId: 'all',
  country: 'all',
  sourceName: 'all',
  originType: 'all',
  directPing: 'any',
  chainRetry: 'any',
  speedFloor: 'any',
  svcAiStudio: 'any',
  svcYouTube: 'any',
  svcTelegram: 'any',
  maxLatencyMs: null,
  minDownloadMbps: null,
  minUploadMbps: null,
  minPassedCriteriaCount: null,
};

export function resolveProfileOriginType(profile: ProfileAddress): OriginType {
  if (profile.originType) return profile.originType;
  const src = (profile.sourceName || '').toLowerCase();
  if (src.includes('manual') || src.includes('вручн')) return 'manual';
  if (src.includes('lan')) return 'lan';
  if (src.includes('import') || src.includes('импорт') || src.includes('clipboard')) return 'import';
  return 'pool';
}

export function formatProfileOrigin(profile: ProfileAddress): {
  type: OriginType;
  badge: string;
  sourceLabel: string;
} {
  const type = resolveProfileOriginType(profile);
  const badgeMap: Record<OriginType, string> = {
    pool: 'Пул',
    manual: 'Вручную',
    import: 'Импорт',
    lan: 'LAN',
  };
  const sourceLabel = profile.sourceName?.trim() || (type === 'manual' ? 'Локальный ввод' : 'Не указан');
  return {
    type,
    badge: badgeMap[type],
    sourceLabel,
  };
}

export function createEmptyMarkers(): ProfileMarkers {
  return {
    directPing: { state: 'untested' },
    chainRetry: { state: 'untested' },
    speedFloor: { state: 'untested' },
    svcAiStudio: { state: 'untested' },
    svcYouTube: { state: 'untested' },
    svcTelegram: { state: 'untested' },
  };
}

export function applyCriterionMarker(
  profile: ProfileAddress,
  key: CriterionKey,
  verdict: {
    state: MarkerState;
    latencyMs?: number;
    downloadMbps?: number;
    uploadMbps?: number;
    reason?: string;
    measuredAt?: string;
  },
): ProfileAddress {
  const now = verdict.measuredAt ?? new Date().toISOString();
  const nextMarkers: ProfileMarkers = {
    ...profile.markers,
    [key]: {
      ...verdict,
      measuredAt: now,
    },
  };

  let nextLatency = profile.latencyMs;
  if (key === 'directPing' || key === 'chainRetry') {
    if (verdict.state === 'passed' && typeof verdict.latencyMs === 'number') {
      nextLatency = verdict.latencyMs;
    } else if (key === 'directPing' && verdict.state === 'failed') {
      nextLatency = null;
    }
  }

  let nextDl = profile.downloadMbps;
  let nextUl = profile.uploadMbps;
  if (key === 'speedFloor') {
    if (typeof verdict.downloadMbps === 'number') {
      nextDl = verdict.downloadMbps;
    } else if (verdict.state === 'failed') {
      nextDl = 0;
    }
    if (typeof verdict.uploadMbps === 'number') {
      nextUl = verdict.uploadMbps;
    } else if (verdict.state === 'failed') {
      nextUl = 0;
    }
  }

  return {
    ...profile,
    latencyMs: nextLatency,
    downloadMbps: nextDl,
    uploadMbps: nextUl,
    markers: nextMarkers,
    updatedAt: now,
  };
}

export function countPassedCriteria(profile: ProfileAddress): number {
  let count = 0;
  for (const key of CRITERION_KEYS) {
    if (profile.markers[key]?.state === 'passed') {
      count += 1;
    }
  }
  return count;
}

export function countFailedCriteria(profile: ProfileAddress): number {
  let count = 0;
  for (const key of CRITERION_KEYS) {
    if (profile.markers[key]?.state === 'failed') {
      count += 1;
    }
  }
  return count;
}

/**
 * Compliance score (0..1000) used to rank addresses by how many DB criteria
 * they satisfy, rewarding service availability, speed floor, and lower latency.
 */
export function computeComplianceScore(profile: ProfileAddress): number {
  let score = 0;
  if (profile.markers.directPing.state === 'passed') score += 200;
  if (profile.markers.chainRetry.state === 'passed') score += 80;
  if (profile.markers.speedFloor.state === 'passed') score += 220;
  if (profile.markers.svcAiStudio.state === 'passed') score += 180;
  if (profile.markers.svcYouTube.state === 'passed') score += 160;
  if (profile.markers.svcTelegram.state === 'passed') score += 160;

  if (typeof profile.latencyMs === 'number' && profile.latencyMs > 0) {
    score += Math.max(0, 60 - Math.min(60, Math.round(profile.latencyMs / 10)));
  }
  if (typeof profile.downloadMbps === 'number' && profile.downloadMbps > 0) {
    score += Math.min(40, Math.round(profile.downloadMbps / 5));
  }
  return score;
}

function matchesTriFilter(state: MarkerState, filter: TriFilter): boolean {
  if (filter === 'any') return true;
  if (filter === 'untested') return state === 'untested' || state === 'skipped';
  return state === filter;
}

export function matchesFilterCriteria(
  profile: ProfileAddress,
  criteria: AddressFilterCriteria,
): boolean {
  if (criteria.protocol !== 'all' && profile.protocol !== criteria.protocol) {
    return false;
  }
  if (criteria.groupId !== 'all' && profile.groupId !== criteria.groupId) {
    return false;
  }
  if (criteria.country !== 'all' && profile.country.toUpperCase() !== criteria.country.toUpperCase()) {
    return false;
  }
  if (criteria.sourceName !== 'all' && profile.sourceName !== criteria.sourceName) {
    return false;
  }
  if (criteria.originType && criteria.originType !== 'all') {
    if (resolveProfileOriginType(profile) !== criteria.originType) {
      return false;
    }
  }

  const q = criteria.search.trim().toLowerCase();
  if (q.length > 0) {
    const portMatch = q.startsWith('port=')
      ? String(profile.port) === q.slice(5).trim()
      : false;
    const origin = formatProfileOrigin(profile);
    const textHit =
      profile.name.toLowerCase().includes(q) ||
      profile.host.toLowerCase().includes(q) ||
      profile.country.toLowerCase().includes(q) ||
      profile.protocol.toLowerCase().includes(q) ||
      String(profile.port).includes(q) ||
      profile.groupName.toLowerCase().includes(q) ||
      origin.badge.toLowerCase().includes(q) ||
      profile.sourceName.toLowerCase().includes(q);
    if (!portMatch && !textHit) {
      return false;
    }
  }

  if (!matchesTriFilter(profile.markers.directPing.state, criteria.directPing)) return false;
  if (!matchesTriFilter(profile.markers.chainRetry.state, criteria.chainRetry)) return false;
  if (!matchesTriFilter(profile.markers.speedFloor.state, criteria.speedFloor)) return false;
  if (!matchesTriFilter(profile.markers.svcAiStudio.state, criteria.svcAiStudio)) return false;
  if (!matchesTriFilter(profile.markers.svcYouTube.state, criteria.svcYouTube)) return false;
  if (!matchesTriFilter(profile.markers.svcTelegram.state, criteria.svcTelegram)) return false;

  if (criteria.maxLatencyMs !== null) {
    if (profile.latencyMs === null || profile.latencyMs > criteria.maxLatencyMs) {
      return false;
    }
  }
  if (criteria.minDownloadMbps !== null) {
    if (profile.downloadMbps === null || profile.downloadMbps < criteria.minDownloadMbps) {
      return false;
    }
  }
  if (criteria.minUploadMbps !== null) {
    if (profile.uploadMbps === null || profile.uploadMbps < criteria.minUploadMbps) {
      return false;
    }
  }
  if (criteria.minPassedCriteriaCount !== null) {
    if (countPassedCriteria(profile) < criteria.minPassedCriteriaCount) {
      return false;
    }
  }

  return true;
}

function compareNullableNumbers(
  a: number | null,
  b: number | null,
  direction: SortDirection,
): number {
  if (a === null && b === null) return 0;
  if (a === null) return 1; // Unmeasured entries always sort after measured entries
  if (b === null) return -1;
  return direction === 'asc' ? a - b : b - a;
}

export function filterAndSortProfiles(
  profiles: ProfileAddress[],
  criteria: AddressFilterCriteria,
  sortField: SortField,
  sortDirection: SortDirection,
): ProfileAddress[] {
  const filtered = profiles.filter((p) => matchesFilterCriteria(p, criteria));
  return [...filtered].sort((a, b) => {
    let cmp = 0;
    switch (sortField) {
      case 'compliance': {
        const diff = computeComplianceScore(a) - computeComplianceScore(b);
        cmp = sortDirection === 'desc' ? -diff : diff;
        if (cmp === 0) {
          cmp = compareNullableNumbers(a.latencyMs, b.latencyMs, 'asc');
        }
        break;
      }
      case 'latency':
        cmp = compareNullableNumbers(a.latencyMs, b.latencyMs, sortDirection);
        break;
      case 'download':
        cmp = compareNullableNumbers(a.downloadMbps, b.downloadMbps, sortDirection);
        break;
      case 'upload':
        cmp = compareNullableNumbers(a.uploadMbps, b.uploadMbps, sortDirection);
        break;
      case 'name':
        cmp =
          sortDirection === 'asc'
            ? a.name.localeCompare(b.name)
            : b.name.localeCompare(a.name);
        break;
      case 'protocol':
        cmp =
          sortDirection === 'asc'
            ? a.protocol.localeCompare(b.protocol)
            : b.protocol.localeCompare(a.protocol);
        break;
      case 'country':
        cmp =
          sortDirection === 'asc'
            ? a.country.localeCompare(b.country)
            : b.country.localeCompare(a.country);
        break;
      case 'source':
        cmp =
          sortDirection === 'asc'
            ? a.sourceName.localeCompare(b.sourceName)
            : b.sourceName.localeCompare(a.sourceName);
        break;
      case 'updatedAt':
        cmp =
          sortDirection === 'asc'
            ? a.updatedAt.localeCompare(b.updatedAt)
            : b.updatedAt.localeCompare(a.updatedAt);
        break;
    }
    if (cmp !== 0) return cmp;
    return a.name.localeCompare(b.name);
  });
}
