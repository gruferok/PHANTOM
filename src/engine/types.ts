export type ProtocolType = 'vless' | 'vmess' | 'trojan' | 'hysteria2' | 'shadowsocks' | 'tuic';

export type MarkerState = 'untested' | 'passed' | 'failed' | 'skipped';

export type CriterionKey =
  | 'directPing'
  | 'chainRetry'
  | 'speedFloor'
  | 'svcAiStudio'
  | 'svcYouTube'
  | 'svcTelegram';

export interface CriterionVerdict {
  state: MarkerState;
  latencyMs?: number;
  downloadMbps?: number;
  uploadMbps?: number;
  reason?: string;
  measuredAt?: string;
}

export type ProfileMarkers = Record<CriterionKey, CriterionVerdict>;

export type OriginType = 'pool' | 'manual' | 'import' | 'lan';

export interface ProfileAddress {
  id: string;
  name: string;
  protocol: ProtocolType;
  host: string;
  port: number;
  country: string;
  groupId: string;
  groupName: string;
  sourceName: string;
  originType?: OriginType;
  originDetail?: string;
  rawUri?: string;
  latencyMs: number | null;
  downloadMbps: number | null;
  uploadMbps: number | null;
  markers: ProfileMarkers;
  /** Deterministic probe profile characteristics for offline/hybrid runner */
  probeProfile?: {
    baseLatencyMs: number;
    baseDownloadMbps: number;
    baseUploadMbps: number;
    directReachable: boolean;
    chainReachable: boolean;
    aiStudioOk: boolean;
    youtubeOk: boolean;
    telegramOk: boolean;
    failureReason?: string;
  };
  updatedAt: string;
}

export type TestRunMode = 'ping' | 'speed' | 'pipeline';

export type PipelineStageId =
  | 'directPing'
  | 'chainRetry'
  | 'speedFloor'
  | 'serviceChecks';

export type PipelineStatus = 'idle' | 'running' | 'paused' | 'completed' | 'aborted';

export interface StageCheckpoint {
  stage: PipelineStageId;
  pendingIds: string[];
  completedIds: string[];
  passedIds: string[];
  failedIds: string[];
}

export interface PipelineCheckpoint {
  runId: string;
  mode: TestRunMode;
  status: PipelineStatus;
  targetIds: string[];
  stages: PipelineStageId[];
  currentStageIndex: number;
  stageStates: Record<PipelineStageId, StageCheckpoint>;
  startedAt: string;
  updatedAt: string;
  pausedAt?: string;
  recoveredFromDisk?: boolean;
  concurrency?: number;
  referenceProfileId?: string | null;
  referenceProfileName?: string;
  referenceGroupName?: string;
  activeWorkerIds?: string[];
  thresholds: {
    maxLatencyMs: number;
    minDownloadMbps: number;
    minUploadMbps: number;
  };
}

export type TriFilter = 'any' | 'passed' | 'failed' | 'untested';

export interface AddressFilterCriteria {
  search: string;
  protocol: ProtocolType | 'all';
  groupId: string;
  country: string;
  sourceName: string;
  originType?: OriginType | 'all';
  directPing: TriFilter;
  chainRetry: TriFilter;
  speedFloor: TriFilter;
  svcAiStudio: TriFilter;
  svcYouTube: TriFilter;
  svcTelegram: TriFilter;
  maxLatencyMs: number | null;
  minDownloadMbps: number | null;
  minUploadMbps: number | null;
  minPassedCriteriaCount: number | null;
}

export type SortField =
  | 'compliance'
  | 'latency'
  | 'download'
  | 'upload'
  | 'name'
  | 'protocol'
  | 'country'
  | 'source'
  | 'updatedAt';

export type SortDirection = 'asc' | 'desc';

export type ScheduleKind = 'pool_update' | 'pipeline_recheck';
export type ScheduleCadence = 'interval' | 'daily';
export type CollisionPolicy = 'queue' | 'skip';

export interface ScheduleJob {
  id: string;
  name: string;
  kind: ScheduleKind;
  testMode?: TestRunMode;
  enabled: boolean;
  cadence: ScheduleCadence;
  intervalMinutes: number;
  dailyTimeHHMM: string;
  targetGroupId: string;
  runPipelineAfterPoolUpdate: boolean;
  collisionPolicy: CollisionPolicy;
  lastRunAt: string | null;
  lastAttemptAt: string | null;
  lastStatus: 'never' | 'success' | 'failed' | 'queued';
  lastError?: string;
  queuedSince?: string | null;
  nextDueAt: string | null;
}

export interface PoolSource {
  id: string;
  name: string;
  url: string;
  enabled: boolean;
  lastRefreshAt: string | null;
  lastStatus: 'never' | 'ok' | 'error';
  importedCount: number;
  errorMessage?: string;
}

export interface PortLease {
  port: number;
  purpose: 'probe_http' | 'probe_socks' | 'xray_gate' | 'singbox_mixed' | 'tun_dns';
  ownerId: string;
  state: 'reserved_bound' | 'active_listening' | 'released';
  allocatedAt: string;
}

export interface RoutingRuleSpec {
  id: string;
  priority: number;
  matcherType: 'rule_set' | 'domain_suffix' | 'ip_cidr' | 'port' | 'process_name';
  matcherValue: string;
  outbound: 'direct' | 'proxy' | 'dns-out' | 'block';
  ruleSetRefCount: number;
  ruleSetLoaded: boolean;
  ruleSetPathResolved: string;
  expectedPath: string;
}

export interface EngineSettings {
  useFixedPortLease: boolean;
  useAtomicRuleSwap: boolean;
  keepRuleSetRefsLocked: boolean;
  syncDirectDomainsPath: boolean;
  probeStepDelayMs: number;
  concurrency?: number;
  referenceProfileId?: string | null;
  thresholds?: {
    maxLatencyMs: number;
    minDownloadMbps: number;
    minUploadMbps: number;
  };
}

export interface DiagnosticLogEntry {
  id: string;
  timestamp: string;
  level: 'info' | 'warn' | 'error';
  subsystem: 'pipeline' | 'scheduler' | 'rules' | 'ports' | 'pool';
  message: string;
}

export interface AuditFinding {
  id: string;
  severity: 'critical' | 'high' | 'medium';
  area: 'rules_ports' | 'pipeline' | 'pause_resume' | 'persistence' | 'scheduler' | 'db_markers';
  title: string;
  repoLocation: string;
  rootCause: string;
  fixImplemented: string;
}

export type RouteProfileRuleAttributeKey =
  | 'ip_version'
  | 'network'
  | 'protocol'
  | 'inbound'
  | 'domain'
  | 'domain_suffix'
  | 'domain_keyword'
  | 'domain_regex'
  | 'rule_set'
  | 'ip_cidr'
  | 'ip_is_private'
  | 'port'
  | 'process_name';

export interface RouteProfileRule {
  id: string;
  name: string;
  action: 'route' | 'hijack-dns' | 'sniff' | 'reject';
  outbound: string;
  ip_version?: '4' | '6';
  network?: string[];
  protocol?: string[];
  inbound?: string[];
  domain?: string[];
  domain_suffix?: string[];
  domain_keyword?: string[];
  domain_regex?: string[];
  rule_set?: string[];
  ip_cidr?: string[];
  ip_is_private?: boolean;
  port?: number[];
  process_name?: string[];
}

export interface RouteProfile {
  id: string;
  name: string;
  finalOutbound: string;
  active: boolean;
  rules: RouteProfileRule[];
  updatedAt: string;
}

export interface PersistedState {
  version: number;
  profiles: ProfileAddress[];
  poolSources: PoolSource[];
  schedules: ScheduleJob[];
  checkpoint: PipelineCheckpoint | null;
  routingRules: RoutingRuleSpec[];
  routeProfiles?: RouteProfile[];
  activeRouteProfileId?: string;
  portLeases: PortLease[];
  settings: EngineSettings;
  logs: DiagnosticLogEntry[];
}
