import { useMemo, useState } from 'react';
import { CalendarClock, Play, Plus, RefreshCw, Trash2, Zap } from 'lucide-react';
import type {
  CollisionPolicy,
  PoolSource,
  ScheduleCadence,
  ScheduleJob,
  ScheduleKind,
  TestRunMode,
} from '../engine/types';

interface SchedulerPoolViewProps {
  schedules: ScheduleJob[];
  poolSources: PoolSource[];
  groups: Array<{ id: string; name: string }>;
  runnerActive: boolean;
  busy: boolean;
  onRefreshPool: (sourceIds?: string[]) => void;
  onRefreshPoolAndTest: (targetGroupId: string, mode: TestRunMode) => void;
  onTogglePoolSource: (id: string, enabled: boolean) => void;
  onDeletePoolSource: (id: string) => void;
  onAddPoolSource: (payload: { name: string; url: string }) => Promise<void>;
  onCreateSchedule: (payload: Partial<ScheduleJob>) => Promise<void>;
  onToggleSchedule: (id: string, enabled: boolean) => void;
  onRunScheduleNow: (id: string) => void;
  onDeleteSchedule: (id: string) => void;
}

const MODE_LABELS: Record<TestRunMode, string> = {
  pipeline: 'Полный пайплайн',
  ping: 'Только Ping',
  speed: 'Только Скорость',
};

export function SchedulerPoolView({
  schedules,
  poolSources,
  groups,
  runnerActive,
  busy,
  onRefreshPool,
  onRefreshPoolAndTest,
  onTogglePoolSource,
  onDeletePoolSource,
  onAddPoolSource,
  onCreateSchedule,
  onToggleSchedule,
  onRunScheduleNow,
  onDeleteSchedule,
}: SchedulerPoolViewProps) {
  const [jobName, setJobName] = useState('');
  const [jobKind, setJobKind] = useState<ScheduleKind>('pool_update');
  const [testMode, setTestMode] = useState<TestRunMode>('pipeline');
  const [targetGroupId, setTargetGroupId] = useState('all');
  const [cadence, setCadence] = useState<ScheduleCadence>('interval');
  const [intervalMinutes, setIntervalMinutes] = useState('180');
  const [dailyTimeHHMM, setDailyTimeHHMM] = useState('04:30');
  const [collisionPolicy, setCollisionPolicy] = useState<CollisionPolicy>('queue');
  const [autoPipeline, setAutoPipeline] = useState(true);
  const [jobError, setJobError] = useState<string | null>(null);

  const [sourceName, setSourceName] = useState('');
  const [sourceUrl, setSourceUrl] = useState('');
  const [sourceError, setSourceError] = useState<string | null>(null);

  const groupNameMap = useMemo(
    () => new Map<string, string>(groups.map((g) => [g.id, g.name])),
    [groups],
  );
  const hasEnabledPoolSource = useMemo(
    () => poolSources.some((s) => s.enabled),
    [poolSources],
  );

  const handleCreateJob = async (e: React.FormEvent) => {
    e.preventDefault();
    setJobError(null);
    if (!jobName.trim()) {
      setJobError('Укажите название задачи расписания.');
      return;
    }
    await onCreateSchedule({
      name: jobName.trim(),
      kind: jobKind,
      testMode,
      cadence,
      intervalMinutes: Math.max(1, Number(intervalMinutes) || 60),
      dailyTimeHHMM,
      targetGroupId,
      runPipelineAfterPoolUpdate: jobKind === 'pool_update' ? autoPipeline : false,
      collisionPolicy,
      enabled: true,
    });
    setJobName('');
  };

  const handleCreateSource = async (e: React.FormEvent) => {
    e.preventDefault();
    setSourceError(null);
    if (!sourceName.trim() || !sourceUrl.trim()) {
      setSourceError('Укажите название и URL источника подписок.');
      return;
    }
    await onAddPoolSource({ name: sourceName.trim(), url: sourceUrl.trim() });
    setSourceName('');
    setSourceUrl('');
  };

  return (
    <div className="space-y-4">
      {/* Unified Pool + Pipeline Scheduler */}
      <section className="bg-white border border-slate-200 rounded-xl p-5">
        <div className="flex flex-col lg:flex-row lg:items-center justify-between gap-4 pb-4 border-b border-slate-200">
          <div>
            <h1 className="text-xl font-bold tracking-tight text-slate-900">
              Планировщик тестирования и подкачки пула
            </h1>
            <p className="mt-1 text-xs text-slate-600">
              Назначение периодической подкачки новых адресов из пула и регулярного тестирования любой группы без потери тиков при занятом пайплайне.
            </p>
          </div>
          <div className="flex flex-wrap items-center gap-2">
            <button
              type="button"
              onClick={() => onRefreshPool()}
              disabled={busy || !hasEnabledPoolSource}
              title={hasEnabledPoolSource ? 'Подкачать свежие адреса из активных источников пула' : 'Включите хотя бы один источник пула ниже'}
              className="inline-flex items-center gap-1.5 px-3.5 py-2 text-xs font-medium bg-white border border-slate-300 text-slate-800 rounded-lg hover:bg-slate-50 disabled:opacity-50 whitespace-nowrap"
            >
              <RefreshCw className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Подкачать с пула</span>
            </button>
            <button
              type="button"
              onClick={() => onRefreshPoolAndTest(targetGroupId, testMode)}
              disabled={busy || runnerActive || !hasEnabledPoolSource}
              title={
                !hasEnabledPoolSource
                  ? 'Включите хотя бы один источник пула ниже'
                  : runnerActive
                    ? 'Сначала остановите активный тест'
                    : 'Подкачать свежие адреса и сразу запустить тест'
              }
              className="inline-flex items-center gap-1.5 px-3.5 py-2 text-xs font-medium bg-blue-700 text-white rounded-lg hover:bg-blue-800 disabled:opacity-50 whitespace-nowrap"
            >
              <Zap className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Подкачать + Протестировать</span>
            </button>
          </div>
        </div>

        {/* Schedule List */}
        <div className="mt-4 overflow-x-auto">
          <table className="w-full text-left border-collapse" data-testid="schedules-table">
            <thead>
              <tr className="bg-slate-50 border-b border-slate-200 text-xs font-semibold text-slate-600">
                <th className="py-2 px-3">Задача расписания</th>
                <th className="py-2 px-3">Тип / Режим</th>
                <th className="py-2 px-3">Группа</th>
                <th className="py-2 px-3">Расписание</th>
                <th className="py-2 px-3">Коллизия</th>
                <th className="py-2 px-3">Статус</th>
                <th className="py-2 px-3">След. запуск</th>
                <th className="py-2 px-3 text-right">Управление</th>
              </tr>
            </thead>
            <tbody className="divide-y divide-slate-100 text-xs">
              {schedules.map((job) => (
                <tr key={job.id} className="hover:bg-slate-50/80">
                  <td className="py-2.5 px-3">
                    <div className="font-medium text-sm text-slate-900">{job.name}</div>
                    <div className="text-[11px] text-slate-500">
                      {job.kind === 'pool_update' && job.runPipelineAfterPoolUpdate
                        ? 'Подкачка пула → автозапуск тестирования'
                        : job.kind === 'pool_update'
                          ? 'Только подкачка новых адресов'
                          : 'Плановое тестирование выбранной группы'}
                    </div>
                  </td>
                  <td className="py-2.5 px-3 text-slate-700 whitespace-nowrap">
                    <div>{job.kind === 'pool_update' ? 'Подкачка пула' : 'Тестирование'}</div>
                    <div className="text-[11px] text-slate-500">
                      {MODE_LABELS[job.testMode ?? 'pipeline']}
                    </div>
                  </td>
                  <td className="py-2.5 px-3 text-slate-700 whitespace-nowrap">
                    {job.targetGroupId === 'all'
                      ? 'Все группы'
                      : groupNameMap.get(job.targetGroupId) ?? job.targetGroupId}
                  </td>
                  <td className="py-2.5 px-3 font-mono tabular-nums text-slate-700 whitespace-nowrap">
                    {job.cadence === 'interval'
                      ? `Каждые ${job.intervalMinutes} мин`
                      : `Ежедневно в ${job.dailyTimeHHMM}`}
                  </td>
                  <td className="py-2.5 px-3 text-slate-700 whitespace-nowrap">
                    {job.collisionPolicy === 'queue' ? 'В очередь' : 'Пропустить'}
                  </td>
                  <td className="py-2.5 px-3 whitespace-nowrap">
                    <span
                      className={
                        job.lastStatus === 'success'
                          ? 'text-emerald-700 font-medium'
                          : job.lastStatus === 'queued'
                            ? 'text-amber-700 font-medium'
                            : job.lastStatus === 'failed'
                              ? 'text-red-700 font-medium'
                              : 'text-slate-500'
                      }
                    >
                      {job.lastStatus === 'success'
                        ? 'Выполнено'
                        : job.lastStatus === 'queued'
                          ? 'В очереди'
                          : job.lastStatus === 'failed'
                            ? `Ошибка (${job.lastError ?? 'сбой'})`
                            : 'Ожидает'}
                    </span>
                  </td>
                  <td className="py-2.5 px-3 font-mono tabular-nums text-slate-600 whitespace-nowrap">
                    {job.enabled && job.nextDueAt
                      ? new Date(job.nextDueAt).toLocaleTimeString('ru-RU', {
                          hour: '2-digit',
                          minute: '2-digit',
                        })
                      : 'Отключено'}
                  </td>
                  <td className="py-2.5 px-3 text-right">
                    <div className="inline-flex items-center gap-1.5">
                      <button
                        type="button"
                        onClick={() => onToggleSchedule(job.id, !job.enabled)}
                        className="px-2 py-1 text-xs font-medium border border-slate-300 rounded-md bg-white text-slate-700 hover:bg-slate-50"
                      >
                        {job.enabled ? 'Выкл.' : 'Вкл.'}
                      </button>
                      <button
                        type="button"
                        onClick={() => onRunScheduleNow(job.id)}
                        aria-label={`Выполнить ${job.name}`}
                        className="inline-flex items-center gap-1 px-2.5 py-1 text-xs font-medium bg-slate-900 text-white rounded-md hover:bg-slate-800"
                      >
                        <Play className="w-3 h-3" aria-hidden="true" />
                        <span>Запуск</span>
                      </button>
                      <button
                        type="button"
                        onClick={() => onDeleteSchedule(job.id)}
                        aria-label={`Удалить расписание ${job.name}`}
                        className="p-1 text-slate-400 hover:text-red-700 rounded-md hover:bg-red-50"
                      >
                        <Trash2 className="w-4 h-4" aria-hidden="true" />
                      </button>
                    </div>
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>

        {/* Create New Schedule Form */}
        <form onSubmit={handleCreateJob} className="mt-5 pt-4 border-t border-slate-200 grid grid-cols-1 sm:grid-cols-12 gap-2.5 items-end">
          <div className="sm:col-span-3">
            <label htmlFor="sched-name" className="block text-[11px] font-medium text-slate-700 mb-1">
              Название задачи
            </label>
            <input
              id="sched-name"
              type="text"
              value={jobName}
              onChange={(e) => setJobName(e.target.value)}
              placeholder="Ночная синхронизация пула"
              className="w-full px-2.5 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
            />
          </div>

          <div className="sm:col-span-2">
            <label htmlFor="sched-kind" className="block text-[11px] font-medium text-slate-700 mb-1">
              Действие
            </label>
            <select
              id="sched-kind"
              value={jobKind}
              onChange={(e) => setJobKind(e.target.value as ScheduleKind)}
              className="w-full px-2.5 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
            >
              <option value="pool_update">Подкачка пула</option>
              <option value="pipeline_recheck">Тест адресов</option>
            </select>
          </div>

          <div className="sm:col-span-2">
            <label htmlFor="sched-mode" className="block text-[11px] font-medium text-slate-700 mb-1">
              Режим теста
            </label>
            <select
              id="sched-mode"
              value={testMode}
              onChange={(e) => setTestMode(e.target.value as TestRunMode)}
              className="w-full px-2.5 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
            >
              <option value="pipeline">Полный пайплайн</option>
              <option value="ping">Только Ping</option>
              <option value="speed">Только Скорость</option>
            </select>
          </div>

          <div className="sm:col-span-2">
            <label htmlFor="sched-group" className="block text-[11px] font-medium text-slate-700 mb-1">
              Целевая группа
            </label>
            <select
              id="sched-group"
              value={targetGroupId}
              onChange={(e) => setTargetGroupId(e.target.value)}
              className="w-full px-2.5 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
            >
              <option value="all">Все группы</option>
              {groups.map((g) => (
                <option key={g.id} value={g.id}>
                  {g.name}
                </option>
              ))}
            </select>
          </div>

          <div className="sm:col-span-1">
            <label htmlFor="sched-cadence" className="block text-[11px] font-medium text-slate-700 mb-1">
              Цикл
            </label>
            <select
              id="sched-cadence"
              value={cadence}
              onChange={(e) => setCadence(e.target.value as ScheduleCadence)}
              className="w-full px-2 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
            >
              <option value="interval">Интервал</option>
              <option value="daily">Ежедневно</option>
            </select>
          </div>

          <div className="sm:col-span-1">
            {cadence === 'interval' ? (
              <>
                <label htmlFor="sched-mins" className="block text-[11px] font-medium text-slate-700 mb-1">
                  Мин.
                </label>
                <input
                  id="sched-mins"
                  type="number"
                  min={1}
                  value={intervalMinutes}
                  onChange={(e) => setIntervalMinutes(e.target.value)}
                  className="w-full px-2 py-1.5 text-xs font-mono tabular-nums border border-slate-300 rounded-lg bg-white text-slate-900"
                />
              </>
            ) : (
              <>
                <label htmlFor="sched-hhmm" className="block text-[11px] font-medium text-slate-700 mb-1">
                  Время
                </label>
                <input
                  id="sched-hhmm"
                  type="time"
                  value={dailyTimeHHMM}
                  onChange={(e) => setDailyTimeHHMM(e.target.value)}
                  className="w-full px-2 py-1.5 text-xs font-mono tabular-nums border border-slate-300 rounded-lg bg-white text-slate-900"
                />
              </>
            )}
          </div>

          <div className="sm:col-span-1">
            <button
              type="submit"
              className="w-full inline-flex items-center justify-center gap-1 px-2.5 py-1.5 text-xs font-medium bg-blue-700 text-white rounded-lg hover:bg-blue-800 whitespace-nowrap"
            >
              <CalendarClock className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Создать</span>
            </button>
          </div>

          <div className="sm:col-span-12 flex flex-wrap items-center justify-between gap-3 text-xs text-slate-700 pt-1">
            {jobKind === 'pool_update' ? (
              <label className="inline-flex items-center gap-2">
                <input
                  id="sched-auto-pipe"
                  type="checkbox"
                  checked={autoPipeline}
                  onChange={(e) => setAutoPipeline(e.target.checked)}
                  className="rounded border-slate-300"
                />
                <span>Автоматически запускать тестирование после подкачки новых адресов из пула</span>
              </label>
            ) : (
              <span />
            )}

            <label className="inline-flex items-center gap-2">
              <span className="text-[11px] text-slate-600">При занятом пайплайне:</span>
              <select
                id="sched-collision"
                value={collisionPolicy}
                onChange={(e) => setCollisionPolicy(e.target.value as CollisionPolicy)}
                className="px-2 py-1 text-xs border border-slate-300 rounded-md bg-white text-slate-900"
              >
                <option value="queue">Ставить в очередь (без потери тика)</option>
                <option value="skip">Пропускать</option>
              </select>
            </label>
          </div>

          {jobError && <p className="sm:col-span-12 text-xs text-red-700 font-medium">{jobError}</p>}
        </form>
      </section>

      {/* Pool Sources */}
      <section className="bg-white border border-slate-200 rounded-xl p-5">
        <h2 className="text-base font-semibold text-slate-900">Источники пула подписок</h2>
        <div className="mt-3 overflow-x-auto">
          <table className="w-full text-left border-collapse">
            <thead>
              <tr className="bg-slate-50 border-b border-slate-200 text-xs font-semibold text-slate-600">
                <th className="py-2 px-3">Источник</th>
                <th className="py-2 px-3">URL подписки</th>
                <th className="py-2 px-3 text-right">Импортировано</th>
                <th className="py-2 px-3">Статус</th>
                <th className="py-2 px-3 text-right">Действия</th>
              </tr>
            </thead>
            <tbody className="divide-y divide-slate-100 text-xs">
              {poolSources.map((src) => (
                <tr key={src.id}>
                  <td className="py-2 px-3 font-medium text-sm text-slate-900">{src.name}</td>
                  <td className="py-2 px-3 font-mono text-slate-600">{src.url}</td>
                  <td className="py-2 px-3 text-right font-mono tabular-nums text-slate-800">
                    {src.importedCount}
                  </td>
                  <td className="py-2 px-3 font-medium">
                    {!src.enabled ? (
                      <span className="text-slate-400">Отключен</span>
                    ) : src.lastStatus === 'ok' ? (
                      <span className="text-emerald-700">Актуален</span>
                    ) : src.lastStatus === 'error' ? (
                      <span className="text-red-700">Ошибка</span>
                    ) : (
                      <span className="text-slate-600">Новый</span>
                    )}
                  </td>
                  <td className="py-2 px-3 text-right whitespace-nowrap">
                    <div className="inline-flex items-center gap-1.5">
                      <button
                        type="button"
                        onClick={() => onTogglePoolSource(src.id, !src.enabled)}
                        disabled={busy}
                        className="px-2 py-1 text-[11px] font-medium border border-slate-300 rounded bg-white text-slate-700 hover:bg-slate-50"
                      >
                        {src.enabled ? 'Выкл.' : 'Вкл.'}
                      </button>
                      <button
                        type="button"
                        onClick={() => onRefreshPool([src.id])}
                        disabled={busy || !src.enabled}
                        className="px-2 py-1 text-[11px] font-medium border border-slate-300 rounded bg-white text-slate-800 hover:bg-slate-50 disabled:opacity-40"
                      >
                        Подкачать
                      </button>
                      <button
                        type="button"
                        onClick={() => onDeletePoolSource(src.id)}
                        disabled={busy}
                        aria-label={`Удалить источник ${src.name}`}
                        className="p-1 text-slate-400 hover:text-red-700 rounded hover:bg-red-50"
                      >
                        <Trash2 className="w-3.5 h-3.5" aria-hidden="true" />
                      </button>
                    </div>
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>

        <form onSubmit={handleCreateSource} className="mt-4 pt-4 border-t border-slate-200 grid grid-cols-1 sm:grid-cols-12 gap-2.5 items-end">
          <div className="sm:col-span-4">
            <label htmlFor="src-name" className="block text-[11px] font-medium text-slate-700 mb-1">
              Название источника
            </label>
            <input
              id="src-name"
              type="text"
              value={sourceName}
              onChange={(e) => setSourceName(e.target.value)}
              placeholder="Backup Europe Feed"
              className="w-full px-2.5 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900"
            />
          </div>
          <div className="sm:col-span-6">
            <label htmlFor="src-url" className="block text-[11px] font-medium text-slate-700 mb-1">
              URL подписки
            </label>
            <input
              id="src-url"
              type="url"
              value={sourceUrl}
              onChange={(e) => setSourceUrl(e.target.value)}
              placeholder="https://example.org/sub.txt"
              className="w-full px-2.5 py-1.5 text-xs font-mono border border-slate-300 rounded-lg bg-white text-slate-900"
            />
          </div>
          <div className="sm:col-span-2">
            <button
              type="submit"
              className="w-full inline-flex items-center justify-center gap-1.5 px-3 py-1.5 text-xs font-medium bg-white border border-slate-300 text-slate-800 rounded-lg hover:bg-slate-50"
            >
              <Plus className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Добавить</span>
            </button>
          </div>
          {sourceError && (
            <p className="sm:col-span-12 text-xs text-red-700 font-medium">{sourceError}</p>
          )}
        </form>
      </section>
    </div>
  );
}
