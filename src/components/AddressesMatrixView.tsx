import { useMemo, useState } from 'react';
import {
  AlertTriangle,
  ArrowUpDown,
  Check,
  Minus,
  Pause,
  Play,
  Plus,
  RotateCcw,
  Search,
  Square,
  Trash2,
  X,
} from 'lucide-react';
import {
  computeComplianceScore,
  countPassedCriteria,
  DEFAULT_FILTER_CRITERIA,
  filterAndSortProfiles,
} from '../engine/markersFilterSort';
import { computeCheckpointProgress } from '../engine/pipelineRunner';
import type {
  AddressFilterCriteria,
  CriterionKey,
  CriterionVerdict,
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
  busy: boolean;
  onStartRun: (mode: TestRunMode, targetIds?: string[]) => void;
  onPauseRun: () => void;
  onResumeRun: () => void;
  onAbortRun: () => void;
  onClearCheckpoint: () => void;
  onResetMarkers: (targetIds?: string[]) => void;
  onAddProfile: (payload: {
    name: string;
    protocol: ProtocolType;
    host: string;
    port: number;
    country: string;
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
        title={`${label}: Пройден (${fullDetail})`}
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
  busy,
  onStartRun,
  onPauseRun,
  onResumeRun,
  onAbortRun,
  onClearCheckpoint,
  onResetMarkers,
  onAddProfile,
  onDeleteProfile,
}: AddressesMatrixViewProps) {
  const [filters, setFilters] = useState<AddressFilterCriteria>(DEFAULT_FILTER_CRITERIA);
  const [sortField, setSortField] = useState<SortField>('compliance');
  const [sortDirection, setSortDirection] = useState<SortDirection>('desc');
  const [showAddForm, setShowAddForm] = useState(false);

  const [newName, setNewName] = useState('');
  const [newHost, setNewHost] = useState('');
  const [newPort, setNewPort] = useState('443');
  const [newProtocol, setNewProtocol] = useState<ProtocolType>('vless');
  const [newCountry, setNewCountry] = useState('DE');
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

  const toggleSort = (field: SortField, defaultDir: SortDirection = 'asc') => {
    if (sortField === field) {
      setSortDirection((d) => (d === 'asc' ? 'desc' : 'asc'));
    } else {
      setSortField(field);
      setSortDirection(defaultDir);
    }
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
    await onAddProfile({
      name: newName.trim(),
      host: newHost.trim(),
      port: portNum,
      protocol: newProtocol,
      country: newCountry.trim() || 'XX',
    });
    setNewName('');
    setNewHost('');
    setNewPort('443');
    setShowAddForm(false);
  };

  const filteredIds = visibleProfiles.map((p) => p.id);

  return (
    <div className="space-y-6">
      {/* Page Title & Runner Toolbar */}
      <section className="bg-white border border-slate-200 rounded-xl p-6">
        <div className="flex flex-col xl:flex-row xl:items-center xl:justify-between gap-4 pb-5 border-b border-slate-200">
          <div className="shrink-0">
            <h1 className="text-2xl font-bold tracking-tight text-slate-900">
              Матрица адресов и критериев БД
            </h1>
            <p className="mt-1 text-sm text-slate-600 whitespace-nowrap">
              Всего адресов: <span className="font-mono tabular-nums font-medium text-slate-900">{summary.total}</span>
              {' · '}Ping/Chain ОК: <span className="font-mono tabular-nums font-medium text-emerald-700">{summary.pingOk}</span>
              {' · '}Speed ОК: <span className="font-mono tabular-nums font-medium text-emerald-700">{summary.speedOk}</span>
              {' · '}AI Studio ОК: <span className="font-mono tabular-nums font-medium text-emerald-700">{summary.aiOk}</span>
            </p>
          </div>

          <div className="flex flex-wrap items-center justify-end gap-2">
            <button
              type="button"
              onClick={() => onStartRun('ping', filteredIds)}
              disabled={busy || isRunning || isPaused || filteredIds.length === 0}
              className="px-3 py-2 text-xs font-medium bg-white border border-slate-300 text-slate-800 rounded-lg hover:bg-slate-50 disabled:opacity-45 whitespace-nowrap shrink-0"
            >
              Тест Ping ({filteredIds.length})
            </button>
            <button
              type="button"
              onClick={() => onStartRun('speed', filteredIds)}
              disabled={busy || isRunning || isPaused || filteredIds.length === 0}
              className="px-3 py-2 text-xs font-medium bg-white border border-slate-300 text-slate-800 rounded-lg hover:bg-slate-50 disabled:opacity-45 whitespace-nowrap shrink-0"
            >
              Тест Скорости ({filteredIds.length})
            </button>
            <button
              type="button"
              onClick={() => onStartRun('pipeline', filteredIds)}
              disabled={busy || isRunning || isPaused || filteredIds.length === 0}
              className="px-3 py-2 text-xs font-medium bg-blue-700 text-white rounded-lg hover:bg-blue-800 disabled:opacity-45 whitespace-nowrap shrink-0"
            >
              Полный пайплайн ({filteredIds.length})
            </button>

            {isRunning && (
              <button
                type="button"
                onClick={onPauseRun}
                disabled={busy}
                className="inline-flex items-center gap-1.5 px-3 py-2 text-xs font-medium bg-amber-600 text-white rounded-lg hover:bg-amber-700 whitespace-nowrap shrink-0"
              >
                <Pause className="w-3.5 h-3.5" aria-hidden="true" />
                <span>Пауза</span>
              </button>
            )}

            {isPaused && (
              <button
                type="button"
                onClick={onResumeRun}
                disabled={busy}
                className="inline-flex items-center gap-1.5 px-3 py-2 text-xs font-medium bg-emerald-700 text-white rounded-lg hover:bg-emerald-800 whitespace-nowrap shrink-0"
              >
                <Play className="w-3.5 h-3.5" aria-hidden="true" />
                <span>Продолжить</span>
              </button>
            )}

            {(isRunning || isPaused) && (
              <button
                type="button"
                onClick={onAbortRun}
                disabled={busy}
                className="inline-flex items-center gap-1.5 px-3 py-2 text-xs font-medium bg-white border border-red-300 text-red-700 rounded-lg hover:bg-red-50 whitespace-nowrap shrink-0"
              >
                <Square className="w-3.5 h-3.5" aria-hidden="true" />
                <span>Стоп</span>
              </button>
            )}

            <button
              type="button"
              onClick={() => onResetMarkers(filteredIds)}
              disabled={busy || isRunning || isPaused}
              title="Очистить сохранённые маркеры перед новым тестом"
              className="inline-flex items-center gap-1.5 px-3 py-2 text-xs font-medium bg-white border border-slate-300 text-slate-700 rounded-lg hover:bg-slate-50 disabled:opacity-45 whitespace-nowrap shrink-0"
            >
              <RotateCcw className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Сброс отметок</span>
            </button>

            <button
              type="button"
              onClick={() => setShowAddForm((v) => !v)}
              className="inline-flex items-center gap-1.5 px-3 py-2 text-xs font-medium bg-white border border-slate-300 text-slate-700 rounded-lg hover:bg-slate-50 whitespace-nowrap shrink-0"
            >
              <Plus className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Добавить адрес</span>
            </button>
          </div>
        </div>

        {/* Checkpoint & Progress Strip */}
        {checkpoint && (
          <div className="mt-4 p-4 rounded-lg bg-slate-50 border border-slate-200" data-testid="checkpoint-panel">
            <div className="flex flex-col sm:flex-row sm:items-center justify-between gap-3">
              <div className="space-y-1">
                <div className="flex flex-wrap items-center gap-2 text-sm font-semibold text-slate-900">
                  {checkpoint.recoveredFromDisk && (
                    <span className="inline-flex items-center gap-1 text-amber-700">
                      <AlertTriangle className="w-4 h-4" aria-hidden="true" />
                      <span>Восстановлено после перезапуска ·</span>
                    </span>
                  )}
                  <span>
                    Режим: {checkpoint.mode} · Статус:{' '}
                    {checkpoint.status === 'running'
                      ? 'Выполняется'
                      : checkpoint.status === 'paused'
                        ? 'На паузе (чекпоинт на диске)'
                        : checkpoint.status === 'completed'
                          ? 'Завершено'
                          : 'Прервано'}
                  </span>
                </div>
                <p className="text-xs text-slate-600 font-mono tabular-nums">
                  {progress.currentStage ? STAGE_TITLES[progress.currentStage] ?? progress.currentStage : 'Все этапы завершены'}
                  {' · '}Прогресс: {progress.completedSteps}/{progress.totalSteps} ({progress.percent}%)
                  {' · '}Обновлено: {new Date(checkpoint.updatedAt).toLocaleTimeString('ru-RU')}
                </p>
              </div>

              {(checkpoint.status === 'completed' || checkpoint.status === 'aborted') && (
                <button
                  type="button"
                  onClick={onClearCheckpoint}
                  className="px-3 py-1.5 text-xs font-medium text-slate-700 bg-white border border-slate-300 rounded-md hover:bg-slate-100 whitespace-nowrap shrink-0"
                >
                  Скрыть отчёт прогона
                </button>
              )}
            </div>

            <div className="mt-3 h-2 w-full bg-slate-200 rounded-full overflow-hidden">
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
          <form onSubmit={handleAddSubmit} className="mt-4 pt-4 border-t border-slate-200 grid grid-cols-1 sm:grid-cols-6 gap-3 items-end">
            <div className="sm:col-span-2">
              <label htmlFor="addr-name" className="block text-xs font-medium text-slate-700 mb-1">
                Название профиля
              </label>
              <input
                id="addr-name"
                type="text"
                value={newName}
                onChange={(e) => setNewName(e.target.value)}
                placeholder="DE-Relay-09 · VLESS"
                className="w-full px-3 py-2 text-sm border border-slate-300 rounded-lg bg-white text-slate-900"
              />
            </div>
            <div className="sm:col-span-2">
              <label htmlFor="addr-host" className="block text-xs font-medium text-slate-700 mb-1">
                Хост / IP
              </label>
              <input
                id="addr-host"
                type="text"
                value={newHost}
                onChange={(e) => setNewHost(e.target.value)}
                placeholder="de-09.example.net"
                className="w-full px-3 py-2 text-sm font-mono border border-slate-300 rounded-lg bg-white text-slate-900"
              />
            </div>
            <div>
              <label htmlFor="addr-port" className="block text-xs font-medium text-slate-700 mb-1">
                Порт
              </label>
              <input
                id="addr-port"
                type="number"
                min={1}
                max={65535}
                value={newPort}
                onChange={(e) => setNewPort(e.target.value)}
                className="w-full px-3 py-2 text-sm font-mono tabular-nums border border-slate-300 rounded-lg bg-white text-slate-900"
              />
            </div>
            <div className="flex gap-2">
              <div className="flex-1">
                <label htmlFor="addr-proto" className="block text-xs font-medium text-slate-700 mb-1">
                  Протокол
                </label>
                <select
                  id="addr-proto"
                  value={newProtocol}
                  onChange={(e) => setNewProtocol(e.target.value as ProtocolType)}
                  className="w-full px-2.5 py-2 text-sm border border-slate-300 rounded-lg bg-white text-slate-900"
                >
                  <option value="vless">vless</option>
                  <option value="trojan">trojan</option>
                  <option value="hysteria2">hysteria2</option>
                  <option value="vmess">vmess</option>
                  <option value="shadowsocks">shadowsocks</option>
                  <option value="tuic">tuic</option>
                </select>
              </div>
              <div className="w-16">
                <label htmlFor="addr-country" className="block text-xs font-medium text-slate-700 mb-1">
                  Страна
                </label>
                <input
                  id="addr-country"
                  type="text"
                  maxLength={3}
                  value={newCountry}
                  onChange={(e) => setNewCountry(e.target.value)}
                  className="w-full px-2 py-2 text-sm font-mono uppercase border border-slate-300 rounded-lg bg-white text-slate-900"
                />
              </div>
            </div>
            {formError && (
              <p className="sm:col-span-6 text-xs text-red-700 font-medium">{formError}</p>
            )}
            <div className="sm:col-span-6 flex justify-end gap-2">
              <button
                type="button"
                onClick={() => setShowAddForm(false)}
                className="px-3 py-1.5 text-xs font-medium text-slate-700 border border-slate-300 rounded-lg hover:bg-slate-50"
              >
                Отмена
              </button>
              <button
                type="submit"
                className="px-4 py-1.5 text-xs font-medium text-white bg-blue-700 rounded-lg hover:bg-blue-800"
              >
                Сохранить адрес
              </button>
            </div>
          </form>
        )}

        {/* Multi-Criteria Filtering & Sorting Toolbar */}
        <div className="mt-5 space-y-3">
          <div className="grid grid-cols-1 md:grid-cols-12 gap-3">
            <div className="md:col-span-4 relative">
              <label htmlFor="search-addr" className="sr-only">
                Поиск по адресу, имени, стране или порту
              </label>
              <Search className="w-4 h-4 text-slate-400 absolute left-3 top-1/2 -translate-y-1/2 pointer-events-none" aria-hidden="true" />
              <input
                id="search-addr"
                type="text"
                value={filters.search}
                onChange={(e) => setFilters((prev) => ({ ...prev, search: e.target.value }))}
                placeholder="Поиск: хост, имя, страна, port=443..."
                className="w-full pl-9 pr-3 py-2 text-sm border border-slate-300 rounded-lg bg-white text-slate-900"
              />
            </div>

            <div className="md:col-span-2">
              <label htmlFor="filter-country" className="sr-only">
                Фильтр по стране
              </label>
              <select
                id="filter-country"
                value={filters.country}
                onChange={(e) => setFilters((prev) => ({ ...prev, country: e.target.value }))}
                className="w-full px-3 py-2 text-sm border border-slate-300 rounded-lg bg-white text-slate-900"
              >
                <option value="all">Все страны</option>
                {countries.map((code) => (
                  <option key={code} value={code}>
                    {code}
                  </option>
                ))}
              </select>
            </div>

            <div className="md:col-span-2">
              <label htmlFor="filter-source" className="sr-only">
                Фильтр по подписке / источнику
              </label>
              <select
                id="filter-source"
                value={filters.sourceName}
                onChange={(e) => setFilters((prev) => ({ ...prev, sourceName: e.target.value }))}
                className="w-full px-3 py-2 text-sm border border-slate-300 rounded-lg bg-white text-slate-900"
              >
                <option value="all">Все источники</option>
                {sources.map((src) => (
                  <option key={src} value={src}>
                    {src}
                  </option>
                ))}
              </select>
            </div>

            <div className="md:col-span-2">
              <label htmlFor="filter-max-lat" className="sr-only">
                Макс. пинг (мс)
              </label>
              <input
                id="filter-max-lat"
                type="number"
                min={1}
                placeholder="Пинг ≤ мс"
                value={filters.maxLatencyMs ?? ''}
                onChange={(e) =>
                  setFilters((prev) => ({
                    ...prev,
                    maxLatencyMs: e.target.value ? Number(e.target.value) : null,
                  }))
                }
                className="w-full px-3 py-2 text-sm font-mono tabular-nums border border-slate-300 rounded-lg bg-white text-slate-900"
              />
            </div>

            <div className="md:col-span-2">
              <label htmlFor="filter-min-dl" className="sr-only">
                Мин. загрузка (Мбит/с)
              </label>
              <input
                id="filter-min-dl"
                type="number"
                min={0}
                placeholder="DL ≥ Мбит/с"
                value={filters.minDownloadMbps ?? ''}
                onChange={(e) =>
                  setFilters((prev) => ({
                    ...prev,
                    minDownloadMbps: e.target.value ? Number(e.target.value) : null,
                  }))
                }
                className="w-full px-3 py-2 text-sm font-mono tabular-nums border border-slate-300 rounded-lg bg-white text-slate-900"
              />
            </div>

            <div className="md:col-span-2">
              <label htmlFor="filter-min-ul" className="sr-only">
                Мин. выгрузка (Мбит/с)
              </label>
              <input
                id="filter-min-ul"
                type="number"
                min={0}
                placeholder="UL ≥ Мбит/с"
                value={filters.minUploadMbps ?? ''}
                onChange={(e) =>
                  setFilters((prev) => ({
                    ...prev,
                    minUploadMbps: e.target.value ? Number(e.target.value) : null,
                  }))
                }
                className="w-full px-3 py-2 text-sm font-mono tabular-nums border border-slate-300 rounded-lg bg-white text-slate-900"
              />
            </div>

            <div className="md:col-span-5">
              <label htmlFor="filter-group" className="sr-only">
                Фильтр по группе
              </label>
              <select
                id="filter-group"
                value={filters.groupId}
                onChange={(e) => setFilters((prev) => ({ ...prev, groupId: e.target.value }))}
                className="w-full px-3 py-2 text-sm border border-slate-300 rounded-lg bg-white text-slate-900"
              >
                <option value="all">Все группы</option>
                {groups.map(([id, label]) => (
                  <option key={id} value={id}>
                    {label}
                  </option>
                ))}
              </select>
            </div>

            <div className="md:col-span-5 flex gap-1.5">
              <label htmlFor="sort-field" className="sr-only">
                Сортировка адресов
              </label>
              <select
                id="sort-field"
                value={sortField}
                onChange={(e) => setSortField(e.target.value as SortField)}
                className="flex-1 px-2.5 py-2 text-sm border border-slate-300 rounded-lg bg-white text-slate-900"
              >
                <option value="compliance">По критериям БД</option>
                <option value="latency">По пингу</option>
                <option value="download">По скорости DL</option>
                <option value="upload">По скорости UL</option>
                <option value="country">По стране</option>
                <option value="source">По источнику</option>
                <option value="protocol">По протоколу</option>
                <option value="name">По имени</option>
              </select>
              <button
                type="button"
                aria-label="Переключить направление сортировки"
                onClick={() => setSortDirection((d) => (d === 'asc' ? 'desc' : 'asc'))}
                className="px-2.5 py-2 border border-slate-300 rounded-lg bg-white text-slate-700 hover:bg-slate-50"
              >
                <ArrowUpDown className="w-4 h-4" aria-hidden="true" />
              </button>
            </div>
          </div>

          {/* Interactive Criterion Filter Buttons */}
          <div className="flex flex-wrap items-center gap-2">
            <span className="text-xs font-medium text-slate-600 mr-1">
              Фильтр по отметкам БД:
            </span>
            {(Object.keys(CRITERION_LABELS) as CriterionKey[]).map((key) => {
              const mode = filters[key];
              const suffix =
                mode === 'any'
                  ? 'Любой'
                  : mode === 'passed'
                    ? '✓ ОК'
                    : mode === 'failed'
                      ? '✕ Сбой'
                      : '— Нет теста';
              const style =
                mode === 'passed'
                  ? 'bg-emerald-50 border-emerald-300 text-emerald-800'
                  : mode === 'failed'
                    ? 'bg-red-50 border-red-300 text-red-800'
                    : mode === 'untested'
                      ? 'bg-amber-50 border-amber-300 text-amber-800'
                      : 'bg-slate-100 border-slate-200 text-slate-700 hover:bg-slate-200';
              return (
                <button
                  key={key}
                  type="button"
                  onClick={() => toggleCriterionFilter(key)}
                  className={`px-3 py-1.5 text-xs font-medium border rounded-md transition-colors whitespace-nowrap shrink-0 ${style}`}
                >
                  {CRITERION_LABELS[key]}: {suffix}
                </button>
              );
            })}

            <button
              type="button"
              onClick={() => setFilters(DEFAULT_FILTER_CRITERIA)}
              className="px-2.5 py-1.5 text-xs text-slate-600 hover:text-slate-900 underline underline-offset-2 whitespace-nowrap shrink-0"
            >
              Сбросить фильтры
            </button>
          </div>
        </div>
      </section>

      {/* High-Density Address & Criteria Table */}
      <section className="bg-white border border-slate-200 rounded-xl overflow-hidden">
        <div className="px-6 py-3.5 border-b border-slate-200 flex items-center justify-between text-xs text-slate-600">
          <span>
            Показано адресов: <strong className="font-mono tabular-nums text-slate-900">{visibleProfiles.length}</strong> из{' '}
            <strong className="font-mono tabular-nums text-slate-900">{profiles.length}</strong>
          </span>
          <span>Сортировка: {sortField} ({sortDirection === 'desc' ? 'по убыванию' : 'по возрастанию'})</span>
        </div>

        {visibleProfiles.length === 0 ? (
          <div className="p-12 text-center space-y-3">
            <p className="text-sm font-medium text-slate-800">
              По выбранным критериям адресов не найдено.
            </p>
            <p className="text-xs text-slate-500">
              Ослабьте пороги фильтрации или сбросьте фильтры отметок БД.
            </p>
            <button
              type="button"
              onClick={() => setFilters(DEFAULT_FILTER_CRITERIA)}
              className="px-4 py-2 text-xs font-medium bg-blue-700 text-white rounded-lg hover:bg-blue-800"
            >
              Показать все адреса
            </button>
          </div>
        ) : (
          <div className="overflow-x-auto">
            <table className="w-full text-left border-collapse" data-testid="addresses-table">
              <thead>
                <tr className="bg-slate-50 border-b border-slate-200 text-xs font-semibold text-slate-600 whitespace-nowrap">
                  <th className="py-2.5 px-2">
                    <button type="button" onClick={() => toggleSort('protocol', 'asc')} className="hover:text-slate-900">
                      Тип
                    </button>
                  </th>
                  <th className="py-2.5 px-2">Адрес</th>
                  <th className="py-2.5 px-2">
                    <button type="button" onClick={() => toggleSort('name', 'asc')} className="hover:text-slate-900">
                      Название
                    </button>
                  </th>
                  <th className="py-2.5 px-2">
                    <button type="button" onClick={() => toggleSort('country', 'asc')} className="hover:text-slate-900">
                      Страна
                    </button>
                  </th>
                  <th className="py-2.5 px-2">
                    <button type="button" onClick={() => toggleSort('source', 'asc')} className="hover:text-slate-900">
                      Источник
                    </button>
                  </th>
                  <th className="py-2.5 px-2 text-right">
                    <button type="button" onClick={() => toggleSort('compliance', 'desc')} className="hover:text-slate-900">
                      Соотв.
                    </button>
                  </th>
                  <th className="py-2.5 px-2">
                    <button type="button" onClick={() => toggleSort('latency', 'asc')} className="hover:text-slate-900">
                      Ping
                    </button>
                  </th>
                  <th className="py-2.5 px-2">Chain</th>
                  <th className="py-2.5 px-2">
                    <button type="button" onClick={() => toggleSort('download', 'desc')} className="hover:text-slate-900">
                      DL
                    </button>
                  </th>
                  <th className="py-2.5 px-2 text-right">
                    <button type="button" onClick={() => toggleSort('upload', 'desc')} className="hover:text-slate-900">
                      UL
                    </button>
                  </th>
                  <th className="py-2.5 px-2">AI Studio</th>
                  <th className="py-2.5 px-2">YouTube</th>
                  <th className="py-2.5 px-2">Telegram</th>
                  <th className="py-2.5 px-2 text-right">Действ.</th>
                </tr>
              </thead>
              <tbody className="divide-y divide-slate-100 text-xs">
                {visibleProfiles.map((p) => {
                  const passedCount = countPassedCriteria(p);
                  const score = computeComplianceScore(p);
                  return (
                    <tr key={p.id} className="hover:bg-slate-50/80 transition-colors">
                      <td className="py-2.5 px-2 font-mono uppercase text-slate-600 whitespace-nowrap">
                        {p.protocol === 'shadowsocks' ? 'SS' : p.protocol === 'hysteria2' ? 'Hy2' : p.protocol}
                      </td>
                      <td className="py-2.5 px-2 font-mono tabular-nums text-slate-700 whitespace-nowrap max-w-[180px] truncate" title={`${p.host}:${p.port}`}>
                        {p.host}:{p.port}
                      </td>
                      <td className="py-2.5 px-2 text-[13px] font-medium text-slate-900 whitespace-nowrap max-w-[180px] truncate" title={p.name}>
                        {p.name}
                      </td>
                      <td className="py-2.5 px-2 font-mono uppercase text-slate-700 whitespace-nowrap">
                        {p.country || '—'}
                      </td>
                      <td className="py-2.5 px-2 text-slate-600 whitespace-nowrap max-w-[125px] truncate" title={p.sourceName || '—'}>
                        {p.sourceName || '—'}
                      </td>
                      <td className="py-2.5 px-2 text-right font-mono tabular-nums whitespace-nowrap">
                        <span className="font-semibold text-slate-900">{passedCount}/6</span>
                        <span className="ml-1 text-[11px] text-slate-500">{score}п</span>
                      </td>
                      <td className="py-2.5 px-2">
                        <MarkerCell verdict={p.markers.directPing} label="Direct Ping" />
                      </td>
                      <td className="py-2.5 px-2">
                        <MarkerCell verdict={p.markers.chainRetry} label="Chain Recovery" />
                      </td>
                      <td className="py-2.5 px-2">
                        <MarkerCell verdict={p.markers.speedFloor} label="Speed Floor" />
                      </td>
                      <td className="py-2.5 px-2 text-right font-mono tabular-nums text-slate-700 whitespace-nowrap">
                        {p.uploadMbps !== null ? `${p.uploadMbps.toFixed(1)} М` : '—'}
                      </td>
                      <td className="py-2.5 px-2">
                        <MarkerCell verdict={p.markers.svcAiStudio} label="AI Studio" />
                      </td>
                      <td className="py-2.5 px-2">
                        <MarkerCell verdict={p.markers.svcYouTube} label="YouTube" />
                      </td>
                      <td className="py-2.5 px-2">
                        <MarkerCell verdict={p.markers.svcTelegram} label="Telegram" />
                      </td>
                      <td className="py-2.5 px-2 text-right">
                        <button
                          type="button"
                          onClick={() => onDeleteProfile(p.id)}
                          aria-label={`Удалить ${p.name}`}
                          className="p-1 text-slate-400 hover:text-red-700 rounded-md hover:bg-red-50 transition-colors"
                        >
                          <Trash2 className="w-3.5 h-3.5" aria-hidden="true" />
                        </button>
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
