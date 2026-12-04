import { useState } from 'react';
import { CalendarClock, Play, Plus, RefreshCw, Trash2 } from 'lucide-react';
import type {
  CollisionPolicy,
  PoolSource,
  ScheduleCadence,
  ScheduleJob,
  ScheduleKind,
} from '../engine/types';

interface SchedulerPoolViewProps {
  schedules: ScheduleJob[];
  poolSources: PoolSource[];
  busy: boolean;
  onRefreshPool: () => void;
  onAddPoolSource: (payload: { name: string; url: string }) => Promise<void>;
  onCreateSchedule: (payload: Partial<ScheduleJob>) => Promise<void>;
  onToggleSchedule: (id: string, enabled: boolean) => void;
  onRunScheduleNow: (id: string) => void;
  onDeleteSchedule: (id: string) => void;
}

export function SchedulerPoolView({
  schedules,
  poolSources,
  busy,
  onRefreshPool,
  onAddPoolSource,
  onCreateSchedule,
  onToggleSchedule,
  onRunScheduleNow,
  onDeleteSchedule,
}: SchedulerPoolViewProps) {
  const [jobName, setJobName] = useState('');
  const [jobKind, setJobKind] = useState<ScheduleKind>('pool_update');
  const [cadence, setCadence] = useState<ScheduleCadence>('interval');
  const [intervalMinutes, setIntervalMinutes] = useState('180');
  const [dailyTimeHHMM, setDailyTimeHHMM] = useState('04:30');
  const [collisionPolicy, setCollisionPolicy] = useState<CollisionPolicy>('queue');
  const [autoPipeline, setAutoPipeline] = useState(true);
  const [jobError, setJobError] = useState<string | null>(null);

  const [sourceName, setSourceName] = useState('');
  const [sourceUrl, setSourceUrl] = useState('');
  const [sourceError, setSourceError] = useState<string | null>(null);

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
      cadence,
      intervalMinutes: Math.max(1, Number(intervalMinutes) || 60),
      dailyTimeHHMM,
      targetGroupId: 'all',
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
    <div className="space-y-6">
      {/* Unified Pool + Pipeline Scheduler */}
      <section className="bg-white border border-slate-200 rounded-xl p-6">
        <div className="flex flex-col sm:flex-row sm:items-center justify-between gap-4 pb-5 border-b border-slate-200">
          <div>
            <h1 className="text-2xl font-bold tracking-tight text-slate-900">
              Единый планировщик пула и проверок
            </h1>
            <p className="mt-1 text-sm text-slate-600">
              Исправлена потеря тиков из оригинального PHANTOM: при коллизии активного теста задачи ставятся в очередь и не перезаписывают время последнего успешного запуска.
            </p>
          </div>
          <button
            type="button"
            onClick={onRefreshPool}
            disabled={busy}
            className="inline-flex items-center gap-2 px-4 py-2 text-sm font-medium bg-blue-700 text-white rounded-lg hover:bg-blue-800 disabled:opacity-50 whitespace-nowrap shrink-0"
          >
            <RefreshCw className="w-4 h-4" aria-hidden="true" />
            <span>Обновить пул сейчас</span>
          </button>
        </div>

        {/* Schedule List */}
        <div className="mt-5 overflow-x-auto">
          <table className="w-full text-left border-collapse" data-testid="schedules-table">
            <thead>
              <tr className="bg-slate-50 border-b border-slate-200 text-xs font-semibold text-slate-600">
                <th className="py-2.5 px-4">Задача расписания</th>
                <th className="py-2.5 px-3">Тип</th>
                <th className="py-2.5 px-3">Режим запуска</th>
                <th className="py-2.5 px-3">При занятости</th>
                <th className="py-2.5 px-3">Статус</th>
                <th className="py-2.5 px-3">След. запуск</th>
                <th className="py-2.5 px-3 text-right">Управление</th>
              </tr>
            </thead>
            <tbody className="divide-y divide-slate-100 text-sm">
              {schedules.map((job) => (
                <tr key={job.id} className="hover:bg-slate-50/80">
                  <td className="py-3 px-4">
                    <div className="font-medium text-slate-900">{job.name}</div>
                    <div className="text-xs text-slate-500">
                      {job.kind === 'pool_update' && job.runPipelineAfterPoolUpdate
                        ? 'После обновления пула автоматически запускается пайплайн'
                        : 'Группа: все адреса'}
                    </div>
                  </td>
                  <td className="py-3 px-3 text-xs text-slate-700 whitespace-nowrap">
                    {job.kind === 'pool_update' ? 'Обновление пула' : 'Речек пайплайна'}
                  </td>
                  <td className="py-3 px-3 text-xs font-mono tabular-nums text-slate-700 whitespace-nowrap">
                    {job.cadence === 'interval'
                      ? `Каждые ${job.intervalMinutes} мин`
                      : `Ежедневно в ${job.dailyTimeHHMM}`}
                  </td>
                  <td className="py-3 px-3 text-xs text-slate-700 whitespace-nowrap">
                    {job.collisionPolicy === 'queue' ? 'В очередь' : 'Пропустить'}
                  </td>
                  <td className="py-3 px-3 text-xs whitespace-nowrap">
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
                  <td className="py-3 px-3 text-xs font-mono tabular-nums text-slate-600 whitespace-nowrap">
                    {job.enabled && job.nextDueAt
                      ? new Date(job.nextDueAt).toLocaleTimeString('ru-RU', {
                          hour: '2-digit',
                          minute: '2-digit',
                        })
                      : 'Отключено'}
                  </td>
                  <td className="py-3 px-3 text-right">
                    <div className="inline-flex items-center gap-2">
                      <button
                        type="button"
                        onClick={() => onToggleSchedule(job.id, !job.enabled)}
                        className="px-2.5 py-1 text-xs font-medium border border-slate-300 rounded-md bg-white text-slate-700 hover:bg-slate-50"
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
        <form onSubmit={handleCreateJob} className="mt-6 pt-5 border-t border-slate-200 grid grid-cols-1 sm:grid-cols-12 gap-3 items-end">
          <div className="sm:col-span-3">
            <label htmlFor="sched-name" className="block text-xs font-medium text-slate-700 mb-1">
              Новое расписание
            </label>
            <input
              id="sched-name"
              type="text"
              value={jobName}
              onChange={(e) => setJobName(e.target.value)}
              placeholder="Ночная синхронизация пула"
              className="w-full px-3 py-2 text-sm border border-slate-300 rounded-lg bg-white text-slate-900"
            />
          </div>

          <div className="sm:col-span-2">
            <label htmlFor="sched-kind" className="block text-xs font-medium text-slate-700 mb-1">
              Тип задачи
            </label>
            <select
              id="sched-kind"
              value={jobKind}
              onChange={(e) => setJobKind(e.target.value as ScheduleKind)}
              className="w-full px-3 py-2 text-sm border border-slate-300 rounded-lg bg-white text-slate-900"
            >
              <option value="pool_update">Обновление пула</option>
              <option value="pipeline_recheck">Речек пайплайна</option>
            </select>
          </div>

          <div className="sm:col-span-2">
            <label htmlFor="sched-cadence" className="block text-xs font-medium text-slate-700 mb-1">
              Периодичность
            </label>
            <select
              id="sched-cadence"
              value={cadence}
              onChange={(e) => setCadence(e.target.value as ScheduleCadence)}
              className="w-full px-3 py-2 text-sm border border-slate-300 rounded-lg bg-white text-slate-900"
            >
              <option value="interval">Интервал (мин)</option>
              <option value="daily">Ежедневно (ЧЧ:ММ)</option>
            </select>
          </div>

          <div className="sm:col-span-1">
            {cadence === 'interval' ? (
              <>
                <label htmlFor="sched-mins" className="block text-xs font-medium text-slate-700 mb-1">
                  Минут
                </label>
                <input
                  id="sched-mins"
                  type="number"
                  min={1}
                  value={intervalMinutes}
                  onChange={(e) => setIntervalMinutes(e.target.value)}
                  className="w-full px-2.5 py-2 text-sm font-mono tabular-nums border border-slate-300 rounded-lg bg-white text-slate-900"
                />
              </>
            ) : (
              <>
                <label htmlFor="sched-hhmm" className="block text-xs font-medium text-slate-700 mb-1">
                  Время
                </label>
                <input
                  id="sched-hhmm"
                  type="time"
                  value={dailyTimeHHMM}
                  onChange={(e) => setDailyTimeHHMM(e.target.value)}
                  className="w-full px-2 py-2 text-sm font-mono tabular-nums border border-slate-300 rounded-lg bg-white text-slate-900"
                />
              </>
            )}
          </div>

          <div className="sm:col-span-2">
            <label htmlFor="sched-collision" className="block text-xs font-medium text-slate-700 mb-1">
              Коллизия
            </label>
            <select
              id="sched-collision"
              value={collisionPolicy}
              onChange={(e) => setCollisionPolicy(e.target.value as CollisionPolicy)}
              className="w-full px-3 py-2 text-sm border border-slate-300 rounded-lg bg-white text-slate-900"
            >
              <option value="queue">Ставить в очередь</option>
              <option value="skip">Пропускать</option>
            </select>
          </div>

          <div className="sm:col-span-2">
            <button
              type="submit"
              className="w-full inline-flex items-center justify-center gap-1.5 px-4 py-2 text-sm font-medium bg-blue-700 text-white rounded-lg hover:bg-blue-800 whitespace-nowrap"
            >
              <CalendarClock className="w-4 h-4" aria-hidden="true" />
              <span>Создать</span>
            </button>
          </div>

          {jobKind === 'pool_update' && (
            <div className="sm:col-span-12 flex items-center gap-2 text-xs text-slate-700">
              <input
                id="sched-auto-pipe"
                type="checkbox"
                checked={autoPipeline}
                onChange={(e) => setAutoPipeline(e.target.checked)}
                className="rounded border-slate-300"
              />
              <label htmlFor="sched-auto-pipe">
                Автоматически запускать пайплайн тестирования после обновления пула
              </label>
            </div>
          )}

          {jobError && <p className="sm:col-span-12 text-xs text-red-700 font-medium">{jobError}</p>}
        </form>
      </section>

      {/* Pool Sources */}
      <section className="bg-white border border-slate-200 rounded-xl p-6">
        <h2 className="text-lg font-semibold text-slate-900">Источники пула подписок</h2>
        <div className="mt-4 overflow-x-auto">
          <table className="w-full text-left border-collapse">
            <thead>
              <tr className="bg-slate-50 border-b border-slate-200 text-xs font-semibold text-slate-600">
                <th className="py-2.5 px-4">Источник</th>
                <th className="py-2.5 px-3">URL подписки</th>
                <th className="py-2.5 px-3 text-right">Импортировано</th>
                <th className="py-2.5 px-3">Статус</th>
              </tr>
            </thead>
            <tbody className="divide-y divide-slate-100 text-sm">
              {poolSources.map((src) => (
                <tr key={src.id}>
                  <td className="py-2.5 px-4 font-medium text-slate-900">{src.name}</td>
                  <td className="py-2.5 px-3 font-mono text-xs text-slate-600">{src.url}</td>
                  <td className="py-2.5 px-3 text-right font-mono tabular-nums text-slate-800">
                    {src.importedCount}
                  </td>
                  <td className="py-2.5 px-3 text-xs text-emerald-700 font-medium">
                    {src.lastStatus === 'ok' ? 'Актуален' : src.lastStatus === 'error' ? 'Ошибка' : 'Новый'}
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>

        <form onSubmit={handleCreateSource} className="mt-4 pt-4 border-t border-slate-200 grid grid-cols-1 sm:grid-cols-12 gap-3 items-end">
          <div className="sm:col-span-4">
            <label htmlFor="src-name" className="block text-xs font-medium text-slate-700 mb-1">
              Название источника
            </label>
            <input
              id="src-name"
              type="text"
              value={sourceName}
              onChange={(e) => setSourceName(e.target.value)}
              placeholder="Backup Europe Feed"
              className="w-full px-3 py-2 text-sm border border-slate-300 rounded-lg bg-white text-slate-900"
            />
          </div>
          <div className="sm:col-span-6">
            <label htmlFor="src-url" className="block text-xs font-medium text-slate-700 mb-1">
              URL подписки
            </label>
            <input
              id="src-url"
              type="url"
              value={sourceUrl}
              onChange={(e) => setSourceUrl(e.target.value)}
              placeholder="https://example.org/sub.txt"
              className="w-full px-3 py-2 text-sm font-mono border border-slate-300 rounded-lg bg-white text-slate-900"
            />
          </div>
          <div className="sm:col-span-2">
            <button
              type="submit"
              className="w-full inline-flex items-center justify-center gap-1.5 px-3 py-2 text-sm font-medium bg-white border border-slate-300 text-slate-800 rounded-lg hover:bg-slate-50"
            >
              <Plus className="w-4 h-4" aria-hidden="true" />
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
