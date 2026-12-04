import { Pause, Play, Route, Square } from 'lucide-react';
import type { PipelineCheckpoint } from '../engine/types';

export type WorkspaceTab = 'addresses' | 'scheduler' | 'rules' | 'audit';

interface TopNavProps {
  activeTab: WorkspaceTab;
  onSelectTab: (tab: WorkspaceTab) => void;
  checkpoint: PipelineCheckpoint | null;
  concurrency: number;
  activeRouteProfileName: string;
  onOpenRouteProfile: () => void;
  onPrimaryAction: () => void;
  onAbortAction: () => void;
  busy: boolean;
}

const NAV_ITEMS: Array<{ id: WorkspaceTab; label: string }> = [
  { id: 'addresses', label: 'Адреса и критерии' },
  { id: 'scheduler', label: 'Планировщик и пул' },
  { id: 'rules', label: 'Правила и порты' },
  { id: 'audit', label: 'Аудит PHANTOM' },
];

export function TopNav({
  activeTab,
  onSelectTab,
  checkpoint,
  concurrency,
  activeRouteProfileName,
  onOpenRouteProfile,
  onPrimaryAction,
  onAbortAction,
  busy,
}: TopNavProps) {
  const isRunning = checkpoint?.status === 'running';
  const isPaused = checkpoint?.status === 'paused';
  const isActive = isRunning || isPaused;

  const primaryLabel = isRunning
    ? 'Пауза'
    : isPaused
      ? 'Продолжить'
      : 'Запустить пайплайн';

  return (
    <header className="bg-white border-b border-slate-200 sticky top-0 z-30">
      <div className="max-w-[1560px] mx-auto px-4 sm:px-6 h-14 flex items-center justify-between gap-4">
        <span className="text-base font-bold tracking-tight text-slate-900 whitespace-nowrap shrink-0">
          PHANTOM Control
        </span>

        <nav className="flex items-center gap-5 overflow-x-auto" aria-label="Разделы консоли">
          {NAV_ITEMS.map((item) => {
            const active = activeTab === item.id;
            return (
              <button
                key={item.id}
                type="button"
                onClick={() => onSelectTab(item.id)}
                className={`py-2 text-sm font-medium transition-colors whitespace-nowrap shrink-0 border-b-2 ${
                  active
                    ? 'text-blue-700 border-blue-700'
                    : 'text-slate-600 border-transparent hover:text-slate-900'
                }`}
              >
                {item.label}
              </button>
            );
          })}
        </nav>

        <div className="flex items-center gap-2 shrink-0">
          <button
            type="button"
            onClick={onOpenRouteProfile}
            data-testid="open-route-profile-btn"
            title={`Открыть правила текущего профиля маршрутизации (${activeRouteProfileName})`}
            className="inline-flex items-center gap-1.5 px-3 py-1.5 text-xs font-medium bg-white border border-slate-300 text-slate-800 rounded-lg hover:bg-slate-50 transition-colors whitespace-nowrap shrink-0"
          >
            <Route className="w-3.5 h-3.5 text-blue-700 shrink-0" aria-hidden="true" />
            <span className="max-w-[140px] truncate">Правила: {activeRouteProfileName}</span>
          </button>

          {isActive && (
            <span className="hidden sm:inline-flex items-center px-2 py-1 text-xs font-mono tabular-nums bg-slate-100 text-slate-700 rounded-md whitespace-nowrap">
              {checkpoint?.concurrency ?? concurrency} пот.
            </span>
          )}
          <button
            type="button"
            onClick={onPrimaryAction}
            disabled={busy}
            className={`inline-flex items-center gap-1.5 px-3.5 py-1.5 text-xs font-medium text-white rounded-lg disabled:opacity-50 transition-colors whitespace-nowrap shrink-0 ${
              isRunning
                ? 'bg-amber-600 hover:bg-amber-700'
                : isPaused
                  ? 'bg-emerald-700 hover:bg-emerald-800'
                  : 'bg-blue-700 hover:bg-blue-800'
            }`}
          >
            {isRunning ? (
              <Pause className="w-3.5 h-3.5" aria-hidden="true" />
            ) : (
              <Play className="w-3.5 h-3.5" aria-hidden="true" />
            )}
            <span>{primaryLabel}</span>
          </button>

          {isActive && (
            <button
              type="button"
              onClick={onAbortAction}
              disabled={busy}
              title="Полностью остановить текущее тестирование"
              className="inline-flex items-center gap-1.5 px-3 py-1.5 text-xs font-medium bg-white border border-red-300 text-red-700 rounded-lg hover:bg-red-50 disabled:opacity-50 transition-colors whitespace-nowrap shrink-0"
            >
              <Square className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Стоп</span>
            </button>
          )}
        </div>
      </div>
    </header>
  );
}
