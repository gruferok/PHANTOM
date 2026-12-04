import { useEffect, useMemo, useState } from 'react';
import {
  AlertTriangle,
  ArrowDown,
  ArrowUp,
  ArrowUpDown,
  Check,
  Minus,
  Pause,
  Play,
  Plus,
  RotateCcw,
  Search,
  Square,
  Star,
  Trash2,
  X,
} from 'lucide-react';
import {
  computeComplianceScore,
  countPassedCriteria,
  DEFAULT_FILTER_CRITERIA,
  formatProfileOrigin,
  filterAndSortProfiles,
} from '../engine/markersFilterSort';
import { computeCheckpointProgress } from '../engine/pipelineRunner';
import type {
  AddressFilterCriteria,
  CriterionKey,
  CriterionVerdict,
  EngineSettings,
  OriginType,
  PipelineCheckpoint,
  ProfileAddress,
  ProtocolType,
  SortDirection,
  SortField,
  TestRunMode,
  TriFilter,
} from '../engine/types';

interface AddressesMatrixViewProps {
  profiles: ProfileAddress[];
  checkpoint: PipelineCheckpoint | null;
  settings: EngineSettings;
  busy: boolean;
  onStartRun: (mode: TestRunMode, targetIds?: string[]) => void;
  onPauseRun: () => void;
  onResumeRun: () => void;
  onAbortRun: () => void;
  onClearCheckpoint: () => void;
  onSetConcurrency: (concurrency: number) => void;
  onSelectReferenceProfile: (profileId: string | null) => void;
  onResetMarkers: (targetIds?: string[]) => void;
  onAddProfile: (payload: {
    name: string;
    protocol: ProtocolType;
    host: string;
    port: number;
    country: string;
    groupId?: string;
    groupName?: string;
    sourceName?: string;
    originType?: OriginType;
  }) => Promise<void>;
  onDeleteProfile: (id: string) => void;
}

const CRITERION_LABELS: Record<CriterionKey, string> = {
  directPing: 'Ping',
  chainRetry: 'Chain',
  speedFloor: 'Speed',
  svcAiStudio: 'AI Studio',
  svcYouTube: 'YouTube',
  svcTelegram: 'Telegram',
};

const STAGE_TITLES: Record<string, string> = {
  directPing: 'Этап 1 · Direct Ping',
  chainRetry: 'Этап 2 · Chain Recovery',
  speedFloor: 'Этап 3 · Замер скорости',
  serviceChecks: 'Этап 4 · Проверка сервисов',
};

const ORIGIN_STYLE_MAP: Record<OriginType, string> = {
  pool: 'bg-blue-50 text-blue-700 border-blue-200',
  manual: 'bg-slate-100 text-slate-700 border-slate-300',
  import: 'bg-violet-50 text-violet-700 border-violet-200',
  lan: 'bg-teal-50 text-teal-700 border-teal-200',
};

function MarkerCell({ verdict, label }: { verdict: CriterionVerdict; label: string }) {
  if (verdict.state === 'passed') {
    const fullDetail =
      typeof verdict.latencyMs === 'number'
        ? `${verdict.latencyMs} мс`
        : typeof verdict.downloadMbps === 'number'
          ? `${verdict.downloadMbps.toFixed(0)} Мбит/с`
          : 'ОК';
    const compactDetail =
      typeof verdict.latencyMs === 'number'
        ? `${verdict.latencyMs} мс`
        : typeof verdict.downloadMbps === 'number'
          ? `${verdict.downloadMbps.toFixed(0)} М`
          : 'ОК';
    return (
      <span
        className="inline-flex items-center gap-1 text-xs font-medium text-emerald-700 whitespace-nowrap"
        title={`${label}: Пройден (${fullDetail})${verdict.reason ? ` — ${verdict.reason}` : ''}`}
      >
        <Check className="w-3.5 h-3.5 shrink-0" aria-hidden="true" />
        <span className="font-mono tabular-nums">{compactDetail}</span>
      </span>
    );
  }
  if (verdict.state === 'failed') {
    return (
      <span
        className="inline-flex items-center gap-1 text-xs font-medium text-red-700 whitespace-nowrap"
        title={verdict.reason || `${label}: Не пройден`}
      >
        <X className="w-3.5 h-3.5 shrink-0" aria-hidden="true" />
        <span>Сбой</span>
      </span>
    );
  }
  if (verdict.state === 'skipped') {
    return (
      <span
        className="inline-flex items-center gap-1 text-xs text-slate-500 whitespace-nowrap"
        title={verdict.reason || `${label}: Пропущен`}
      >
        <Minus className="w-3.5 h-3.5 shrink-0" aria-hidden="true" />
        <span>Пропущ.</span>
      </span>
    );
  }
  return (
    <span className="text-xs text-slate-400 whitespace-nowrap" title={`${label}: Не проверялся`}>
      —
    </span>
  );
}

export function AddressesMatrixView({
  profiles,
  checkpoint,
  settings,
  busy,
  onStartRun,
  onPauseRun,
  onResumeRun,
  onAbortRun,
  onClearCheckpoint,
  onSetConcurrency,
  onSelectReferenceProfile,
  onResetMarkers,
  onAddProfile,
  onDeleteProfile,
}: AddressesMatrixViewProps) {
  const [filters, setFilters] = useState<AddressFilterCriteria>(DEFAULT_FILTER_CRITERIA);
  const [sortField, setSortField] = useState<SortField>('compliance');
  const [sortDirection, setSortDirection] = useState<SortDirection>('desc');
  const [showAddForm, setShowAddForm] = useState(false);

  const serverConcurrency = checkpoint?.status === 'running' || checkpoint?.status === 'paused'
    ? (checkpoint.concurrency ?? settings.concurrency ?? 4)
    : (settings.concurrency ?? 4);
  const [threadsDraft, setThreadsDraft] = useState<string>(String(serverConcurrency));

  useEffect(() => {
    setThreadsDraft(String(serverConcurrency));
  }, [serverConcurrency]);

  const [newName, setNewName] = useState('');
  const [newHost, setNewHost] = useState('');
  const [newPort, setNewPort] = useState('443');
  const [newProtocol, setNewProtocol] = useState<ProtocolType>('vless');
  const [newCountry, setNewCountry] = useState('DE');
  const [newGroupId, setNewGroupId] = useState('grp-pool');
  const [newOriginType, setNewOriginType] = useState<OriginType>('manual');
  const [newSourceName, setNewSourceName] = useState('Ручной ввод');
  const [formError, setFormError] = useState<string | null>(null);

  const groups = useMemo(() => {
    const map = new Map<string, string>();
    for (const p of profiles) {
      map.set(p.groupId, p.groupName);
    }
    return Array.from(map.entries());
  }, [profiles]);

  const countries = useMemo(() => {
    return Array.from(new Set(profiles.map((p) => p.country.toUpperCase()).filter(Boolean))).sort();
  }, [profiles]);

  const sources = useMemo(() => {
    return Array.from(new Set(profiles.map((p) => p.sourceName).filter(Boolean))).sort();
  }, [profiles]);

  useEffect(() => {
    setFilters((prev) => {
      let changed = false;
      const next = { ...prev };
      if (prev.groupId !== 'all' && !groups.some(([id]) => id === prev.groupId)) {
        next.groupId = 'all';
        changed = true;
      }
      if (prev.sourceName !== 'all' && !sources.includes(prev.sourceName)) {
        next.sourceName = 'all';
        changed = true;
      }
      if (prev.country !== 'all' && !countries.includes(prev.country.toUpperCase())) {
        next.country = 'all';
        changed = true;
      }
      return changed ? next : prev;
    });
  }, [groups, sources, countries]);

  const toggleSort = (field: SortField, defaultDir: SortDirection = 'asc') => {
    if (sortField === field) {
      setSortDirection((d) => (d === 'asc' ? 'desc' : 'asc'));
    } else {
      setSortField(field);
      setSortDirection(defaultDir);
    }
  };

  const renderSortIcon = (field: SortField) => {
    if (sortField !== field) {
      return <ArrowUpDown className="w-3 h-3 text-slate-400 inline ml-1" aria-hidden="true" />;
    }
    return sortDirection === 'asc' ? (
      <ArrowUp className="w-3 h-3 text-blue-700 inline ml-1" aria-hidden="true" />
    ) : (
      <ArrowDown className="w-3 h-3 text-blue-700 inline ml-1" aria-hidden="true" />
    );
  };

  const visibleProfiles = useMemo(
    () => filterAndSortProfiles(profiles, filters, sortField, sortDirection),
    [profiles, filters, sortField, sortDirection],
  );

  const summary = useMemo(() => {
    let pingOk = 0;
    let speedOk = 0;
    let aiOk = 0;
    for (const p of profiles) {
      if (p.markers.directPing.state === 'passed' || p.markers.chainRetry.state === 'passed') {
        pingOk += 1;
      }
      if (p.markers.speedFloor.state === 'passed') speedOk += 1;
      if (p.markers.svcAiStudio.state === 'passed') aiOk += 1;
    }
    return { total: profiles.length, pingOk, speedOk, aiOk };
  }, [profiles]);

  const progress = computeCheckpointProgress(checkpoint);
  const isRunning = checkpoint?.status === 'running';
  const isPaused = checkpoint?.status === 'paused';
  const isActiveRun = isRunning || isPaused;

  const activeReferenceId =
    (isActiveRun ? checkpoint?.referenceProfileId : undefined) ??
    settings.referenceProfileId ??
    null;
  const activeReferenceProfile = useMemo(
    () => (activeReferenceId ? profiles.find((p) => p.id === activeReferenceId) ?? null : null),
    [profiles, activeReferenceId],
  );

  const applyThreads = (nextVal: number) => {
    const safe = Number.isFinite(nextVal) ? nextVal : serverConcurrency;
    const clamped = Math.max(1, Math.min(32, Math.round(safe)));
    setThreadsDraft(String(clamped));
    onSetConcurrency(clamped);
  };

  const toggleCriterionFilter = (key: CriterionKey) => {
    const order: TriFilter[] = ['any', 'passed', 'failed', 'untested'];
    const current = filters[key];
    const next = order[(order.indexOf(current) + 1) % order.length];
    setFilters((prev) => ({ ...prev, [key]: next }));
  };

  const handleAddSubmit = async (e: React.FormEvent) => {
    e.preventDefault();
    setFormError(null);
    const portNum = Number(newPort);
    if (!newName.trim() || !newHost.trim() || !Number.isFinite(portNum) || portNum < 1 || portNum > 65535) {
      setFormError('Заполните название, хост и корректный порт (1–65535).');
      return;
    }
    const chosenGroup = groups.find(([id]) => id === newGroupId);
    await onAddProfile({
      name: newName.trim(),
      host: newHost.trim(),
      port: portNum,
      protocol: newProtocol,
      country: newCountry.trim() || 'XX',
      groupId: newGroupId,
      groupName: chosenGroup?.[1] ?? 'Локальные / Ручные',
      originType: newOriginType,
      sourceName: newSourceName.trim() || (newOriginType === 'manual' ? 'Ручной ввод' : 'Импорт'),
    });
    setNewName('');
    setNewHost('');
    setNewPort('443');
    setShowAddForm(false);
  };

  const filteredIds = useMemo(() => visibleProfiles.map((p) => p.id), [visibleProfiles]);
  const activeWorkerSet = useMemo(
    () => new Set(isRunning ? checkpoint?.activeWorkerIds ?? [] : []),
    [isRunning, checkpoint?.activeWorkerIds],
  );

  const hasActiveFilters =
    filters.search !== '' ||
    filters.protocol !== 'all' ||
    filters.groupId !== 'all' ||
    filters.country !== 'all' ||
    filters.sourceName !== 'all' ||
    (filters.originType ?? 'all') !== 'all' ||
    filters.maxLatencyMs !== null ||
    filters.minDownloadMbps !== null ||
    filters.minUploadMbps !== null ||
    filters.directPing !== 'any' ||
    filters.chainRetry !== 'any' ||
    filters.speedFloor !== 'any' ||
    filters.svcAiStudio !== 'any' ||
    filters.svcYouTube !== 'any' ||
    filters.svcTelegram !== 'any';

  return (
    <div className="space-y-3">
      {/* Compact Command & Live Execution Bar */}
      <section className="bg-white border border-slate-200 rounded-xl px-4 py-3">
        <div className="flex flex-col lg:flex-row lg:items-center lg:justify-between gap-3">
          <div className="min-w-0">
            <div className="flex flex-wrap items-baseline gap-x-3 gap-y-1">
              <h1 className="text-lg font-bold tracking-tight text-slate-900">
                Матрица адресов и критериев БД
              </h1>
              <span className="text-xs text-slate-600 whitespace-nowrap">
                Всего: <strong className="font-mono tabular-nums text-slate-900">{summary.total}</strong>
                {' · '}Ping: <strong className="font-mono tabular-nums text-emerald-700">{summary.pingOk}</strong>
                {' · '}Speed: <strong className="font-mono tabular-nums text-emerald-700">{summary.speedOk}</strong>
                {' · '}AI Studio: <strong className="font-mono tabular-nums text-emerald-700">{summary.aiOk}</strong>
              </span>
            </div>
          </div>

          <div className="flex flex-wrap items-center gap-1.5">
            <button
              type="button"
              onClick={() => onStartRun('ping', filteredIds)}
              disabled={busy || isActiveRun || filteredIds.length === 0}
              className="px-2.5 py-1.5 text-xs font-medium bg-white border border-slate-300 text-slate-800 rounded-lg hover:bg-slate-50 disabled:opacity-45 whitespace-nowrap"
            >
              Ping ({filteredIds.length})
            </button>
            <button
              type="button"
              onClick={() => onStartRun('speed', filteredIds)}
              disabled={busy || isActiveRun || filteredIds.length === 0}
              className="px-2.5 py-1.5 text-xs font-medium bg-white border border-slate-300 text-slate-800 rounded-lg hover:bg-slate-50 disabled:opacity-45 whitespace-nowrap"
            >
              Скорость ({filteredIds.length})
            </button>
            <button
              type="button"
              onClick={() => onStartRun('pipeline', filteredIds)}
              disabled={busy || isActiveRun || filteredIds.length === 0}
              className="px-3 py-1.5 text-xs font-medium bg-blue-700 text-white rounded-lg hover:bg-blue-800 disabled:opacity-45 whitespace-nowrap"
            >
              Полный пайплайн ({filteredIds.length})
            </button>

            {/* Always-paired Pause/Resume + Stop Cluster */}
            <div className="inline-flex items-center gap-1 pl-1 ml-0.5 border-l border-slate-200" data-testid="pause-stop-cluster">
              {isPaused ? (
                <button
                  type="button"
                  onClick={onResumeRun}
                  disabled={busy}
                  className="inline-flex items-center gap-1 px-2.5 py-1.5 text-xs font-medium bg-emerald-700 text-white rounded-lg hover:bg-emerald-800 disabled:opacity-45 whitespace-nowrap"
                >
                  <Play className="w-3.5 h-3.5" aria-hidden="true" />
                  <span>Продолжить</span>
                </button>
              ) : (
                <button
                  type="button"
                  onClick={onPauseRun}
                  disabled={busy || !isRunning}
                  title={isRunning ? 'Поставить тестирование на паузу с сохранением чекпоинта' : 'Доступно во время тестирования'}
                  className={`inline-flex items-center gap-1 px-2.5 py-1.5 text-xs font-medium rounded-lg whitespace-nowrap ${
                    isRunning
                      ? 'bg-amber-600 text-white hover:bg-amber-700'
                      : 'bg-slate-100 border border-slate-200 text-slate-400 cursor-not-allowed'
                  }`}
                >
                  <Pause className="w-3.5 h-3.5" aria-hidden="true" />
                  <span>Пауза</span>
                </button>
              )}

              <button
                type="button"
                onClick={onAbortRun}
                disabled={busy || !isActiveRun}
                title={isActiveRun ? 'Полностью остановить тестирование' : 'Нет активного прогона'}
                className={`inline-flex items-center gap-1 px-2.5 py-1.5 text-xs font-medium rounded-lg border whitespace-nowrap ${
                  isActiveRun
                    ? 'bg-white border-red-300 text-red-700 hover:bg-red-50'
                    : 'bg-slate-100 border-slate-200 text-slate-400 cursor-not-allowed'
                }`}
              >
                <Square className="w-3.5 h-3.5" aria-hidden="true" />
                <span>Стоп</span>
              </button>
            </div>

            <button
              type="button"
              onClick={() => onResetMarkers(filteredIds)}
              disabled={busy || isActiveRun}
              title="Очистить сохранённые маркеры перед новым тестом"
              className="inline-flex items-center gap-1 px-2.5 py-1.5 text-xs font-medium bg-white border border-slate-300 text-slate-700 rounded-lg hover:bg-slate-50 disabled:opacity-45 whitespace-nowrap"
            >
              <RotateCcw className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Сброс</span>
            </button>

            <button
              type="button"
              onClick={() => setShowAddForm((v) => !v)}
              className="inline-flex items-center gap-1 px-2.5 py-1.5 text-xs font-medium bg-white border border-slate-300 text-slate-700 rounded-lg hover:bg-slate-50 whitespace-nowrap"
            >
              <Plus className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Адрес</span>
            </button>
          </div>
        </div>

        {/* Live Concurrency & Cross-Group Reference Server Controls */}
        <div className="mt-2.5 pt-2.5 border-t border-slate-100 flex flex-col lg:flex-row lg:items-center justify-between gap-3 text-xs">
          {/* Live Thread / Concurrency Controller */}
          <div className="flex flex-wrap items-center gap-2" data-testid="live-concurrency-bar">
            <span className="font-medium text-slate-700 whitespace-nowrap">
              Потоки тестирования{isRunning ? ' (LIVE):' : ':'}
            </span>
            <div className="inline-flex items-center border border-slate-300 rounded-lg bg-white overflow-hidden">
              <button
                type="button"
                aria-label="Уменьшить число потоков"
                onClick={() => applyThreads((Number(threadsDraft) || serverConcurrency) - 1)}
                disabled={busy || (Number(threadsDraft) || serverConcurrency) <= 1}
                className="px-2 py-1 text-slate-700 hover:bg-slate-100 disabled:opacity-40 border-r border-slate-200"
              >
                −
              </button>
              <input
                type="number"
                aria-label="Количество потоков"
                min={1}
                max={32}
                value={threadsDraft}
                onChange={(e) => setThreadsDraft(e.target.value)}
                onBlur={() => {
                  const parsed = Number(threadsDraft);
                  if (!threadsDraft.trim() || !Number.isFinite(parsed)) {
                    setThreadsDraft(String(serverConcurrency));
                    return;
                  }
                  const clamped = Math.max(1, Math.min(32, Math.round(parsed)));
                  if (clamped !== serverConcurrency || String(clamped) !== threadsDraft) {
                    applyThreads(clamped);
                  }
                }}
                onKeyDown={(e) => {
                  if (e.key === 'Enter') {
                    const parsed = Number(threadsDraft);
                    applyThreads(Number.isFinite(parsed) && threadsDraft.trim() ? parsed : serverConcurrency);
                  }
                }}
                className="w-12 py-1 text-center font-mono tabular-nums font-semibold text-slate-900 focus:outline-none"
              />
              <button
                type="button"
                aria-label="Увеличить число потоков"
                onClick={() => applyThreads((Number(threadsDraft) || serverConcurrency) + 1)}
                disabled={busy || (Number(threadsDraft) || serverConcurrency) >= 32}
                className="px-2 py-1 text-slate-700 hover:bg-slate-100 disabled:opacity-40 border-l border-slate-200"
              >
                +
              </button>
            </div>
            <div className="inline-flex items-center gap-1">
              {[1, 4, 8, 16].map((preset) => (
                <button
                  key={preset}
                  type="button"
                  onClick={() => applyThreads(preset)}
                  disabled={busy}
                  className={`px-2 py-1 font-mono rounded-md border text-[11px] transition-colors ${
                    serverConcurrency === preset
                      ? 'bg-blue-50 border-blue-300 text-blue-800 font-semibold'
                      : 'bg-white border-slate-200 text-slate-600 hover:bg-slate-50'
                  }`}
                >
                  {preset}x
                </button>
              ))}
            </div>
            {isRunning && (
              <span className="text-[11px] font-medium text-blue-700 bg-blue-50 px-2 py-0.5 rounded">
                Применяется на лету без остановки
              </span>
            )}
          </div>

          {/* Cross-Group Reference Server Selector */}
          <div className="flex flex-wrap items-center gap-2" data-testid="reference-server-bar">
            <label htmlFor="ref-server-select" className="font-medium text-slate-700 whitespace-nowrap flex items-center gap-1">
              <Star className="w-3.5 h-3.5 text-amber-500 fill-amber-400" aria-hidden="true" />
              <span>Эталонный сервер (для всех групп):</span>
            </label>
            <select
              id="ref-server-select"
              value={activeReferenceId ?? ''}
              onChange={(e) => onSelectReferenceProfile(e.target.value || null)}
              disabled={busy}
              className="px-2.5 py-1 text-xs border border-slate-300 rounded-lg bg-white text-slate-900 max-w-[320px]"
            >
              <option value="">Авто / не выбран</option>
              {profiles.map((p) => (
                <option key={p.id} value={p.id}>
                  [{p.groupName}] {p.name} ({p.country}{p.latencyMs ? ` · ${p.latencyMs}ms` : ''})
                </option>
              ))}
            </select>
            {activeReferenceProfile &&
              filters.groupId !== 'all' &&
              activeReferenceProfile.groupId !== filters.groupId && (
                <span className="text-[11px] font-medium text-emerald-700 bg-emerald-50 border border-emerald-200 px-2 py-0.5 rounded">
                  Из «{activeReferenceProfile.groupName}» → активен для выбранной группы
                </span>
              )}
          </div>
        </div>

        {/* Slim Checkpoint & Progress Strip */}
        {checkpoint && (
          <div className="mt-2.5 px-3 py-2 rounded-lg bg-slate-50 border border-slate-200" data-testid="checkpoint-panel">
            <div className="flex flex-wrap items-center justify-between gap-2 text-xs">
              <div className="flex flex-wrap items-center gap-2 font-medium text-slate-900">
                {checkpoint.recoveredFromDisk && (
                  <span className="inline-flex items-center gap-1 text-amber-700">
                    <AlertTriangle className="w-3.5 h-3.5" aria-hidden="true" />
                    <span>Восстановлено ·</span>
                  </span>
                )}
                <span>
                  {checkpoint.mode.toUpperCase()} ·{' '}
                  {checkpoint.status === 'running'
                    ? 'Выполняется'
                    : checkpoint.status === 'paused'
                      ? 'Пауза (чекпоинт сохранён)'
                      : checkpoint.status === 'completed'
                        ? 'Завершено'
                        : 'Остановлено'}
                </span>
                <span className="font-mono tabular-nums text-slate-600 font-normal">
                  {progress.currentStage ? STAGE_TITLES[progress.currentStage] ?? progress.currentStage : 'Готово'}
                  {' · '}
                  {progress.completedSteps}/{progress.totalSteps} ({progress.percent}%)
                  {' · '}Потоков: {checkpoint.concurrency ?? serverConcurrency}
                  {checkpoint.referenceProfileName
                    ? ` · Эталон: ${checkpoint.referenceProfileName} [${checkpoint.referenceGroupName ?? ''}]`
                    : ''}
                </span>
              </div>

              {(checkpoint.status === 'completed' || checkpoint.status === 'aborted') && (
                <button
                  type="button"
                  onClick={onClearCheckpoint}
                  className="px-2.5 py-1 text-[11px] font-medium text-slate-700 bg-white border border-slate-300 rounded hover:bg-slate-100 whitespace-nowrap"
                >
                  Скрыть
                </button>
              )}
            </div>

            <div className="mt-1.5 h-1.5 w-full bg-slate-200 rounded-full overflow-hidden">
              <div
                className={`h-full transition-all duration-200 ${
                  checkpoint.status === 'paused'
                    ? 'bg-amber-600'
                    : checkpoint.status === 'aborted'
                      ? 'bg-red-600'
                      : checkpoint.status === 'completed'
                        ? 'bg-emerald-600'
                        : 'bg-blue-700'
                }`}
                style={{ width: `${progress.percent}%` }}
              />
            </div>
          </div>
        )}

        {/* Inline Add Address Form */}
        {showAddForm && (
          <form onSubmit={handleAddSubmit} className="mt-3 pt-3 border-t border-slate-200 grid grid-cols-1 sm:grid-cols-12 gap-2.5 items-end">
            <div className="sm:col-span-2">
              <label htmlFor="addr-name" className="block text-[11px] font-medium text-slate-700 mb-1">
                Название профиля
              </label>
              <input
                id="addr-name"
                type="text"
                value={newName}
                onChange={(e) => setNewName(e.target.value)}
                placeholder="DE-Relay-09 · VLESS"
                className="w-full px-2.5 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
              />
            </div>
            <div className="sm:col-span-2">
              <label htmlFor="addr-host" className="block text-[11px] font-medium text-slate-700 mb-1">
                Хост / IP
              </label>
              <input
                id="addr-host"
                type="text"
                value={newHost}
                onChange={(e) => setNewHost(e.target.value)}
                placeholder="de-09.example.net"
                className="w-full px-2.5 py-1.5 text-xs font-mono border border-slate-300 rounded-lg bg-white text-slate-900"
              />
            </div>
            <div className="sm:col-span-1">
              <label htmlFor="addr-port" className="block text-[11px] font-medium text-slate-700 mb-1">
                Порт
              </label>
              <input
                id="addr-port"
                type="number"
                min={1}
                max={65535}
                value={newPort}
                onChange={(e) => setNewPort(e.target.value)}
                className="w-full px-2 py-1.5 text-xs font-mono tabular-nums border border-slate-300 rounded-lg bg-white text-slate-900"
              />
            </div>
            <div className="sm:col-span-1">
              <label htmlFor="addr-proto" className="block text-[11px] font-medium text-slate-700 mb-1">
                Протокол
              </label>
              <select
                id="addr-proto"
                value={newProtocol}
                onChange={(e) => setNewProtocol(e.target.value as ProtocolType)}
                className="w-full px-2 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
              >
                <option value="vless">vless</option>
                <option value="trojan">trojan</option>
                <option value="hysteria2">hysteria2</option>
                <option value="vmess">vmess</option>
                <option value="shadowsocks">shadowsocks</option>
                <option value="tuic">tuic</option>
              </select>
            </div>
            <div className="sm:col-span-1">
              <label htmlFor="addr-country" className="block text-[11px] font-medium text-slate-700 mb-1">
                Страна
              </label>
              <input
                id="addr-country"
                type="text"
                maxLength={3}
                value={newCountry}
                onChange={(e) => setNewCountry(e.target.value)}
                className="w-full px-2 py-1.5 text-xs font-mono uppercase border border-slate-300 rounded-lg bg-white text-slate-900"
              />
            </div>
            <div className="sm:col-span-2">
              <label htmlFor="addr-group" className="block text-[11px] font-medium text-slate-700 mb-1">
                Группа
              </label>
              <select
                id="addr-group"
                value={newGroupId}
                onChange={(e) => setNewGroupId(e.target.value)}
                className="w-full px-2 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
              >
                {groups.map(([id, label]) => (
                  <option key={id} value={id}>
                    {label}
                  </option>
                ))}
                {!groups.some(([id]) => id === 'grp-manual') && (
                  <option value="grp-manual">Локальные / Ручные</option>
                )}
              </select>
            </div>
            <div className="sm:col-span-1">
              <label htmlFor="addr-origin" className="block text-[11px] font-medium text-slate-700 mb-1">
                Откуда
              </label>
              <select
                id="addr-origin"
                value={newOriginType}
                onChange={(e) => {
                  const next = e.target.value as OriginType;
                  setNewOriginType(next);
                  if (next === 'manual') setNewSourceName('Ручной ввод');
                  else if (next === 'import') setNewSourceName('Импорт ссылки');
                  else if (next === 'lan') setNewSourceName('LAN Sync');
                }}
                className="w-full px-2 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
              >
                <option value="manual">Вручную</option>
                <option value="import">Импорт</option>
                <option value="pool">Пул</option>
                <option value="lan">LAN</option>
              </select>
            </div>
            <div className="sm:col-span-2 flex gap-1.5">
              <input
                type="text"
                aria-label="Источник адреса"
                value={newSourceName}
                onChange={(e) => setNewSourceName(e.target.value)}
                placeholder="Источник..."
                className="flex-1 min-w-0 px-2 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
              />
              <button
                type="submit"
                className="px-3 py-1.5 text-xs font-medium text-white bg-blue-700 rounded-lg hover:bg-blue-800 whitespace-nowrap"
              >
                Ок
              </button>
            </div>
            {formError && (
              <p className="sm:col-span-12 text-xs text-red-700 font-medium">{formError}</p>
            )}
          </form>
        )}
      </section>

      {/* Unified Docked Filters + High-Density Table (Zero Gap!) */}
      <section className="bg-white border border-slate-200 rounded-xl overflow-hidden">
        {/* Docked Filter Header directly attached to the table */}
        <div className="px-3 py-2.5 bg-slate-50/90 border-b border-slate-200 space-y-2">
          <div className="flex flex-wrap xl:flex-nowrap items-center gap-2">
            <div className="relative flex-1 min-w-[190px]">
              <label htmlFor="search-addr" className="sr-only">
                Поиск по адресу, имени, стране или порту
              </label>
              <Search className="w-3.5 h-3.5 text-slate-400 absolute left-2.5 top-1/2 -translate-y-1/2 pointer-events-none" aria-hidden="true" />
              <input
                id="search-addr"
                type="text"
                value={filters.search}
                onChange={(e) => setFilters((prev) => ({ ...prev, search: e.target.value }))}
                placeholder="Поиск: хост, имя, источник, port=443..."
                className="w-full pl-8 pr-2.5 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
              />
            </div>

            <select
              id="filter-group"
              aria-label="Фильтр по группе"
              value={filters.groupId}
              onChange={(e) => setFilters((prev) => ({ ...prev, groupId: e.target.value }))}
              className="w-36 shrink-0 px-2 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
            >
              <option value="all">Все группы</option>
              {groups.map(([id, label]) => (
                <option key={id} value={id}>
                  {label}
                </option>
              ))}
            </select>

            <select
              id="filter-protocol"
              aria-label="Фильтр по протоколу"
              value={filters.protocol}
              onChange={(e) =>
                setFilters((prev) => ({
                  ...prev,
                  protocol: e.target.value as ProtocolType | 'all',
                }))
              }
              className="w-28 shrink-0 px-2 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
            >
              <option value="all">Протокол</option>
              <option value="vless">VLESS</option>
              <option value="trojan">Trojan</option>
              <option value="hysteria2">Hysteria2</option>
              <option value="vmess">VMess</option>
              <option value="shadowsocks">SS</option>
              <option value="tuic">TUIC</option>
            </select>

            <select
              id="filter-origin"
              aria-label="Фильтр по происхождению"
              value={filters.originType ?? 'all'}
              onChange={(e) =>
                setFilters((prev) => ({ ...prev, originType: e.target.value as OriginType | 'all' }))
              }
              className="w-28 shrink-0 px-2 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
            >
              <option value="all">Все типы</option>
              <option value="pool">Пул</option>
              <option value="manual">Вручную</option>
              <option value="import">Импорт</option>
              <option value="lan">LAN</option>
            </select>

            <select
              id="filter-source"
              aria-label="Фильтр по источнику"
              value={filters.sourceName}
              onChange={(e) => setFilters((prev) => ({ ...prev, sourceName: e.target.value }))}
              className="w-36 shrink-0 px-2 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
            >
              <option value="all">Все источники</option>
              {sources.map((src) => (
                <option key={src} value={src}>
                  {src}
                </option>
              ))}
            </select>

            <select
              id="filter-country"
              aria-label="Фильтр по стране"
              value={filters.country}
              onChange={(e) => setFilters((prev) => ({ ...prev, country: e.target.value }))}
              className="w-24 shrink-0 px-2 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
            >
              <option value="all">Страна</option>
              {countries.map((code) => (
                <option key={code} value={code}>
                  {code}
                </option>
              ))}
            </select>

            <input
              id="filter-max-lat"
              aria-label="Макс. пинг (мс)"
              type="number"
              min={1}
              placeholder="Ping ≤"
              value={filters.maxLatencyMs ?? ''}
              onChange={(e) =>
                setFilters((prev) => ({
                  ...prev,
                  maxLatencyMs: e.target.value ? Number(e.target.value) : null,
                }))
              }
              className="w-20 shrink-0 px-2 py-1.5 text-xs font-mono tabular-nums border border-slate-300 rounded-lg bg-white text-slate-900"
            />

            <input
              id="filter-min-dl"
              aria-label="Мин. DL (Мбит/с)"
              type="number"
              min={0}
              placeholder="DL ≥"
              value={filters.minDownloadMbps ?? ''}
              onChange={(e) =>
                setFilters((prev) => ({
                  ...prev,
                  minDownloadMbps: e.target.value ? Number(e.target.value) : null,
                }))
              }
              className="w-20 shrink-0 px-2 py-1.5 text-xs font-mono tabular-nums border border-slate-300 rounded-lg bg-white text-slate-900"
            />

            <input
              id="filter-min-ul"
              aria-label="Мин. UL (Мбит/с)"
              type="number"
              min={0}
              placeholder="UL ≥"
              value={filters.minUploadMbps ?? ''}
              onChange={(e) =>
                setFilters((prev) => ({
                  ...prev,
                  minUploadMbps: e.target.value ? Number(e.target.value) : null,
                }))
              }
              className="w-20 shrink-0 px-2 py-1.5 text-xs font-mono tabular-nums border border-slate-300 rounded-lg bg-white text-slate-900"
            />

            <div className="flex items-center gap-1 shrink-0">
              <select
                id="sort-field"
                aria-label="Сортировка адресов"
                value={sortField}
                onChange={(e) => setSortField(e.target.value as SortField)}
                className="w-32 px-2 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
              >
                <option value="compliance">По критериям</option>
                <option value="latency">По пингу</option>
                <option value="download">По DL</option>
                <option value="upload">По UL</option>
                <option value="country">По стране</option>
                <option value="source">По источнику</option>
                <option value="protocol">По протоколу</option>
                <option value="name">По имени</option>
              </select>
              <button
                type="button"
                aria-label="Переключить направление сортировки"
                title={sortDirection === 'asc' ? 'По возрастанию (переключить)' : 'По убыванию (переключить)'}
                onClick={() => setSortDirection((d) => (d === 'asc' ? 'desc' : 'asc'))}
                className="p-1.5 border border-slate-300 rounded-lg bg-white text-slate-700 hover:bg-slate-100"
              >
                {sortDirection === 'asc' ? (
                  <ArrowUp className="w-3.5 h-3.5 text-blue-700" aria-hidden="true" />
                ) : (
                  <ArrowDown className="w-3.5 h-3.5 text-blue-700" aria-hidden="true" />
                )}
              </button>
            </div>
          </div>

          <div className="flex flex-wrap items-center justify-between gap-2">
            <div className="flex flex-wrap items-center gap-1.5">
              <span className="text-[11px] font-medium text-slate-600 mr-0.5">Отметки:</span>
              {(Object.keys(CRITERION_LABELS) as CriterionKey[]).map((key) => {
                const mode = filters[key];
                const suffix =
                  mode === 'any'
                    ? 'Любой'
                    : mode === 'passed'
                      ? '✓ ОК'
                      : mode === 'failed'
                        ? '✕ Сбой'
                        : '— Нет';
                const style =
                  mode === 'passed'
                    ? 'bg-emerald-50 border-emerald-300 text-emerald-800'
                    : mode === 'failed'
                      ? 'bg-red-50 border-red-300 text-red-800'
                      : mode === 'untested'
                        ? 'bg-amber-50 border-amber-300 text-amber-800'
                        : 'bg-white border-slate-200 text-slate-700 hover:bg-slate-100';
                return (
                  <button
                    key={key}
                    type="button"
                    onClick={() => toggleCriterionFilter(key)}
                    className={`px-2 py-1 text-[11px] font-medium border rounded-md transition-colors whitespace-nowrap ${style}`}
                  >
                    {CRITERION_LABELS[key]}: {suffix}
                  </button>
                );
              })}

              {hasActiveFilters && (
                <button
                  type="button"
                  onClick={() => setFilters(DEFAULT_FILTER_CRITERIA)}
                  className="px-2 py-1 text-[11px] text-blue-700 hover:text-blue-900 underline underline-offset-2 whitespace-nowrap"
                >
                  Сбросить фильтры
                </button>
              )}
            </div>

            <div className="text-[11px] text-slate-600 whitespace-nowrap">
              Показано <strong className="font-mono tabular-nums text-slate-900">{visibleProfiles.length}</strong> из{' '}
              <strong className="font-mono tabular-nums text-slate-900">{profiles.length}</strong>
            </div>
          </div>
        </div>

        {/* Table Immediately Attached Below Filter Header */}
        {visibleProfiles.length === 0 ? (
          <div className="p-10 text-center space-y-2.5">
            <p className="text-sm font-medium text-slate-800">
              По выбранным критериям адресов не найдено.
            </p>
            <p className="text-xs text-slate-500">
              Ослабьте пороги фильтрации или сбросьте фильтры отметок БД.
            </p>
            <button
              type="button"
              onClick={() => setFilters(DEFAULT_FILTER_CRITERIA)}
              className="px-3.5 py-1.5 text-xs font-medium bg-blue-700 text-white rounded-lg hover:bg-blue-800"
            >
              Показать все адреса
            </button>
          </div>
        ) : (
          <div className="overflow-x-auto max-h-[68vh] overflow-y-auto">
            <table className="w-full text-left border-collapse" data-testid="addresses-table">
              <thead className="sticky top-0 z-10 bg-slate-50 shadow-[0_1px_0_0_rgb(226,232,240)]">
                <tr className="text-[11px] font-semibold text-slate-600 whitespace-nowrap">
                  <th className="py-2 px-2">
                    <button type="button" onClick={() => toggleSort('protocol', 'asc')} className="hover:text-slate-900">
                      Тип{renderSortIcon('protocol')}
                    </button>
                  </th>
                  <th className="py-2 px-2">Адрес</th>
                  <th className="py-2 px-2">
                    <button type="button" onClick={() => toggleSort('name', 'asc')} className="hover:text-slate-900">
                      Название{renderSortIcon('name')}
                    </button>
                  </th>
                  <th className="py-2 px-2">
                    <button type="button" onClick={() => toggleSort('source', 'asc')} className="hover:text-slate-900">
                      Происхождение / Группа{renderSortIcon('source')}
                    </button>
                  </th>
                  <th className="py-2 px-2">
                    <button type="button" onClick={() => toggleSort('country', 'asc')} className="hover:text-slate-900">
                      Страна{renderSortIcon('country')}
                    </button>
                  </th>
                  <th className="py-2 px-2 text-right">
                    <button type="button" onClick={() => toggleSort('compliance', 'desc')} className="hover:text-slate-900">
                      Соотв.{renderSortIcon('compliance')}
                    </button>
                  </th>
                  <th className="py-2 px-2">
                    <button type="button" onClick={() => toggleSort('latency', 'asc')} className="hover:text-slate-900">
                      Ping{renderSortIcon('latency')}
                    </button>
                  </th>
                  <th className="py-2 px-2">Chain</th>
                  <th className="py-2 px-2">
                    <button type="button" onClick={() => toggleSort('download', 'desc')} className="hover:text-slate-900">
                      DL{renderSortIcon('download')}
                    </button>
                  </th>
                  <th className="py-2 px-2 text-right">
                    <button type="button" onClick={() => toggleSort('upload', 'desc')} className="hover:text-slate-900">
                      UL{renderSortIcon('upload')}
                    </button>
                  </th>
                  <th className="py-2 px-2">AI Studio</th>
                  <th className="py-2 px-2">YouTube</th>
                  <th className="py-2 px-2">Telegram</th>
                  <th className="py-2 px-2 text-right">Действ.</th>
                </tr>
              </thead>
              <tbody className="divide-y divide-slate-100 text-xs">
                {visibleProfiles.map((p) => {
                  const passedCount = countPassedCriteria(p);
                  const score = computeComplianceScore(p);
                  const origin = formatProfileOrigin(p);
                  const isRef = activeReferenceId === p.id;
                  const isActiveWorker = activeWorkerSet.has(p.id);

                  return (
                    <tr
                      key={p.id}
                      className={`transition-colors ${
                        isActiveWorker
                          ? 'bg-blue-50/70'
                          : isRef
                            ? 'bg-amber-50/40 hover:bg-amber-50/70'
                            : 'hover:bg-slate-50/80'
                      }`}
                    >
                      <td className="py-2 px-2 font-mono uppercase text-slate-600 whitespace-nowrap">
                        {p.protocol === 'shadowsocks' ? 'SS' : p.protocol === 'hysteria2' ? 'Hy2' : p.protocol}
                      </td>
                      <td className="py-2 px-2 font-mono tabular-nums text-slate-700 whitespace-nowrap max-w-[175px] truncate" title={`${p.host}:${p.port}`}>
                        {p.host}:{p.port}
                      </td>
                      <td className="py-2 px-2 whitespace-nowrap max-w-[195px]">
                        <div className="flex items-center gap-1.5">
                          <span className="text-[12.5px] font-medium text-slate-900 truncate" title={p.name}>
                            {p.name}
                          </span>
                          {isRef && (
                            <span
                              className="inline-flex items-center gap-0.5 px-1.5 py-0.5 text-[10px] font-semibold bg-amber-100 text-amber-800 border border-amber-300 rounded shrink-0"
                              title="Выбран эталонным сервером для всех групп"
                            >
                              Эталон
                            </span>
                          )}
                          {isActiveWorker && (
                            <span className="inline-block w-1.5 h-1.5 rounded-full bg-blue-600 animate-pulse shrink-0" title="Тестируется сейчас" />
                          )}
                        </div>
                      </td>
                      <td
                        className="py-2 px-2 whitespace-nowrap max-w-[200px]"
                        title={`Тип: ${origin.badge}\nИсточник: ${origin.sourceLabel}\nГруппа: ${p.groupName}${p.originDetail ? `\nДетали: ${p.originDetail}` : ''}`}
                      >
                        <div className="flex items-center gap-1.5">
                          <span className={`px-1.5 py-0.5 text-[10px] font-semibold border rounded shrink-0 ${ORIGIN_STYLE_MAP[origin.type]}`}>
                            {origin.badge}
                          </span>
                          <span className="text-xs text-slate-800 truncate">{origin.sourceLabel}</span>
                        </div>
                        <div className="text-[10.5px] text-slate-500 truncate mt-0.5">
                          Группа: {p.groupName}
                        </div>
                      </td>
                      <td className="py-2 px-2 font-mono uppercase text-slate-700 whitespace-nowrap">
                        {p.country || '—'}
                      </td>
                      <td className="py-2 px-2 text-right font-mono tabular-nums whitespace-nowrap">
                        <span className="font-semibold text-slate-900">{passedCount}/6</span>
                        <span className="ml-1 text-[10.5px] text-slate-500">{score}п</span>
                      </td>
                      <td className="py-2 px-2">
                        <MarkerCell verdict={p.markers.directPing} label="Direct Ping" />
                      </td>
                      <td className="py-2 px-2">
                        <MarkerCell verdict={p.markers.chainRetry} label="Chain Recovery" />
                      </td>
                      <td className="py-2 px-2">
                        <MarkerCell verdict={p.markers.speedFloor} label="Speed Floor" />
                      </td>
                      <td className="py-2 px-2 text-right font-mono tabular-nums text-slate-700 whitespace-nowrap">
                        {p.uploadMbps !== null ? `${p.uploadMbps.toFixed(1)} М` : '—'}
                      </td>
                      <td className="py-2 px-2">
                        <MarkerCell verdict={p.markers.svcAiStudio} label="AI Studio" />
                      </td>
                      <td className="py-2 px-2">
                        <MarkerCell verdict={p.markers.svcYouTube} label="YouTube" />
                      </td>
                      <td className="py-2 px-2">
                        <MarkerCell verdict={p.markers.svcTelegram} label="Telegram" />
                      </td>
                      <td className="py-2 px-2 text-right whitespace-nowrap">
                        <div className="inline-flex items-center gap-0.5">
                          <button
                            type="button"
                            onClick={() => onSelectReferenceProfile(isRef ? null : p.id)}
                            disabled={busy}
                            title={isRef ? 'Снять статус эталонного сервера' : 'Назначить эталонным сервером для всех групп'}
                            aria-label={`Назначить ${p.name} эталоном`}
                            className={`p-1 rounded-md transition-colors ${
                              isRef
                                ? 'text-amber-600 bg-amber-50 hover:bg-amber-100'
                                : 'text-slate-400 hover:text-amber-600 hover:bg-amber-50'
                            }`}
                          >
                            <Star className={`w-3.5 h-3.5 ${isRef ? 'fill-amber-500' : ''}`} aria-hidden="true" />
                          </button>
                          <button
                            type="button"
                            onClick={() => onStartRun('pipeline', [p.id])}
                            disabled={busy || isActiveRun}
                            title="Прогнать полный тест только для этого адреса"
                            aria-label={`Тестировать ${p.name}`}
                            className="p-1 text-slate-400 hover:text-blue-700 rounded-md hover:bg-blue-50 disabled:opacity-35 transition-colors"
                          >
                            <Play className="w-3.5 h-3.5" aria-hidden="true" />
                          </button>
                          <button
                            type="button"
                            onClick={() => onDeleteProfile(p.id)}
                            disabled={busy}
                            aria-label={`Удалить ${p.name}`}
                            className="p-1 text-slate-400 hover:text-red-700 rounded-md hover:bg-red-50 disabled:opacity-35 transition-colors"
                          >
                            <Trash2 className="w-3.5 h-3.5" aria-hidden="true" />
                          </button>
                        </div>
                      </td>
                    </tr>
                  );
                })}
              </tbody>
            </table>
          </div>
        )}
      </section>
    </div>
  );
}
