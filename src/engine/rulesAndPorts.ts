import type { EngineSettings, PortLease, RoutingRuleSpec } from './types';

export interface RuleHealthIssue {
  code:
    | 'RULESET_CLEANUP_EVICTION'
    | 'RULESET_UNLOCKED_RACE'
    | 'DIRECT_DOMAINS_PATH_MISMATCH'
    | 'TUN_ROUTING_LOOP_PORT_STORM'
    | 'PORT_ALLOC_TOCTOU_RACE';
  severity: 'critical' | 'high';
  title: string;
  detail: string;
  affectedRuleId?: string;
}

export interface RuleAuditReport {
  healthy: boolean;
  sequentialPortStormDetected: boolean;
  droppedRulesCount: number;
  issues: RuleHealthIssue[];
}

/**
 * Atomic Port Lease Registry:
 * Fixes PHANTOM's Utils::MkManyPorts() (close-before-bind TOCTOU) and
 * gate.go lazy Xray startup race by keeping ports reserved/bound until handoff.
 */
export function allocateUniquePorts(
  existingLeases: PortLease[],
  count: number,
  purpose: PortLease['purpose'],
  ownerId: string,
  rangeStart = 18080,
  rangeEnd = 19999,
  now: string = new Date().toISOString(),
): { allocated: PortLease[]; nextLeases: PortLease[] } {
  const activePorts = new Set(
    existingLeases
      .filter((l) => l.state !== 'released')
      .map((l) => l.port),
  );

  const allocated: PortLease[] = [];
  for (let p = rangeStart; p <= rangeEnd && allocated.length < count; p++) {
    if (!activePorts.has(p)) {
      activePorts.add(p);
      allocated.push({
        port: p,
        purpose,
        ownerId,
        state: 'reserved_bound',
        allocatedAt: now,
      });
    }
  }

  if (allocated.length < count) {
    throw new Error(`Port pool exhausted: requested ${count}, found ${allocated.length}`);
  }

  return {
    allocated,
    nextLeases: [...existingLeases.filter((l) => l.state !== 'released'), ...allocated],
  };
}

export function releasePortsByOwner(
  leases: PortLease[],
  ownerId: string,
): PortLease[] {
  return leases.filter((l) => l.ownerId !== ownerId);
}

/**
 * Evaluates current routing rules + engine protections for the exact failure modes
 * responsible for periodic rule drops and sequential ephemeral port storms in PHANTOM.
 */
export function diagnoseRulesAndPorts(
  rules: RoutingRuleSpec[],
  leases: PortLease[],
  settings: EngineSettings,
): RuleAuditReport {
  const issues: RuleHealthIssue[] = [];
  let droppedRulesCount = 0;

  for (const rule of rules) {
    if (rule.matcherType === 'rule_set') {
      if (!rule.ruleSetLoaded || rule.ruleSetRefCount === 0) {
        droppedRulesCount += 1;
        issues.push({
          code: 'RULESET_CLEANUP_EVICTION',
          severity: 'critical',
          title: `Набор правил «${rule.matcherValue}» обнулён (refs=${rule.ruleSetRefCount})`,
          detail:
            'В sing-box LocalRuleSet.Cleanup() наборы с refs == 0 при старте сбрасывают s.rules = nil. Последующие вызовы ReplaceRules ничего не матчатся.',
          affectedRuleId: rule.id,
        });
      }

      if (rule.ruleSetPathResolved !== rule.expectedPath && !settings.syncDirectDomainsPath) {
        droppedRulesCount += 1;
        issues.push({
          code: 'DIRECT_DOMAINS_PATH_MISMATCH',
          severity: 'critical',
          title: `Рассинхрон пути для ${rule.matcherValue}`,
          detail: `Резолв «${rule.ruleSetPathResolved}», ожидалось «${rule.expectedPath}». Прямой обход прокси-доменов отвалился.`,
          affectedRuleId: rule.id,
        });
      }
    }
  }

  if (!settings.useAtomicRuleSwap) {
    issues.push({
      code: 'RULESET_UNLOCKED_RACE',
      severity: 'high',
      title: 'Гонка данных LocalRuleSet.Match() при горячей перезагрузке',
      detail:
        'reloadRules() обновляет s.rules под s.access.Lock(), пока Match() читает срез без RLock(), вызывая периодические пропуски правил.',
    });
  }

  if (!settings.useFixedPortLease) {
    issues.push({
      code: 'PORT_ALLOC_TOCTOU_RACE',
      severity: 'high',
      title: 'TOCTOU-гонка портов в MkManyPorts() / gate.go',
      detail:
        'Временные probe-порты закрываются до биндинга ядром, создавая последовательную утечку TCP-портов и ошибки ECONNREFUSED.',
    });
  }

  const directDomainsRule = rules.find(
    (r) => r.matcherType === 'rule_set' && r.matcherValue === 'phantom-direct-domains',
  );
  const directDomainsBroken =
    !directDomainsRule ||
    !directDomainsRule.ruleSetLoaded ||
    directDomainsRule.ruleSetRefCount === 0 ||
    (directDomainsRule.ruleSetPathResolved !== directDomainsRule.expectedPath &&
      !settings.syncDirectDomainsPath);

  const sequentialPortStormDetected = directDomainsBroken || !settings.useFixedPortLease;

  if (directDomainsBroken) {
    issues.push({
      code: 'TUN_ROUTING_LOOP_PORT_STORM',
      severity: 'critical',
      title: 'Петля маршрутизации в TUN вызывает последовательный перебор портов',
      detail:
        'При потере phantom-direct-domains исходящий трафик прокси-серверов заворачивается обратно в throne-tun и перебирает порты по порядку (51420..51499+).',
    });
  }

  // Also detect duplicate active port leases if any exist
  const activeCounts = new Map<number, number>();
  for (const lease of leases) {
    if (lease.state !== 'released') {
      activeCounts.set(lease.port, (activeCounts.get(lease.port) ?? 0) + 1);
    }
  }
  for (const [port, cnt] of activeCounts.entries()) {
    if (cnt > 1) {
      issues.push({
        code: 'PORT_ALLOC_TOCTOU_RACE',
        severity: 'critical',
        title: `Конфликт владения портом :${port}`,
        detail: `${cnt} подсистемы одновременно претендуют на порт ${port}.`,
      });
    }
  }

  return {
    healthy: issues.length === 0,
    sequentialPortStormDetected,
    droppedRulesCount,
    issues,
  };
}

export function remediateRulesAndPorts(
  rules: RoutingRuleSpec[],
  settings: EngineSettings,
): { rules: RoutingRuleSpec[]; settings: EngineSettings } {
  const fixedSettings: EngineSettings = {
    ...settings,
    useFixedPortLease: true,
    useAtomicRuleSwap: true,
    keepRuleSetRefsLocked: true,
    syncDirectDomainsPath: true,
  };

  const fixedRules = rules.map((r) => {
    if (r.matcherType !== 'rule_set') return r;
    return {
      ...r,
      ruleSetLoaded: true,
      ruleSetRefCount: Math.max(1, r.ruleSetRefCount),
      ruleSetPathResolved: r.expectedPath,
    };
  });

  return { rules: fixedRules, settings: fixedSettings };
}

export function simulateLegacyFault(
  rules: RoutingRuleSpec[],
  settings: EngineSettings,
): { rules: RoutingRuleSpec[]; settings: EngineSettings; stormPorts: number[] } {
  const brokenSettings: EngineSettings = {
    ...settings,
    useFixedPortLease: false,
    useAtomicRuleSwap: false,
    keepRuleSetRefsLocked: false,
    syncDirectDomainsPath: false,
  };

  const brokenRules = rules.map((r) => {
    if (r.matcherValue === 'phantom-direct-domains') {
      return {
        ...r,
        ruleSetLoaded: false,
        ruleSetRefCount: 0,
        ruleSetPathResolved: './phantom-direct-domains.json',
      };
    }
    return r;
  });

  const stormPorts = Array.from({ length: 12 }, (_, idx) => 51420 + idx);
  return { rules: brokenRules, settings: brokenSettings, stormPorts };
}
