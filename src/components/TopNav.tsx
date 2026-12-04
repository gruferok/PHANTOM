import type { PipelineCheckpoint } from '../engine/types';

export type WorkspaceTab = 'addresses' | 'scheduler' | 'rules' | 'audit';

interface TopNavProps {
  activeTab: WorkspaceTab;
  onSelectTab: (tab: WorkspaceTab) => void;
  checkpoint: PipelineCheckpoint | null;
  onPrimaryAction: () => void;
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
  onPrimaryAction,
  busy,
}: TopNavProps) {
  const primaryLabel =
    checkpoint?.status === 'running'
      ? 'Пауза теста'
      : checkpoint?.status === 'paused'
        ? 'Продолжить тест'
        : 'Запустить пайплайн';

  return (
    <header className="bg-white border-b border-slate-200">
      <div className="max-w-[1440px] mx-auto px-6 h-16 flex items-center justify-between gap-8">
        <span className="text-lg font-bold tracking-tight text-slate-900 whitespace-nowrap shrink-0">
          PHANTOM Control
        </span>

        <nav className="flex items-center gap-6 overflow-x-auto" aria-label="Разделы консоли">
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

        <div className="shrink-0">
          <button
            type="button"
            onClick={onPrimaryAction}
            disabled={busy}
            className="px-4 py-2 text-sm font-medium text-white bg-blue-700 rounded-lg hover:bg-blue-800 disabled:opacity-50 transition-colors whitespace-nowrap shrink-0 focus-visible:outline-2 focus-visible:outline-offset-2 focus-visible:outline-blue-700"
          >
            {primaryLabel}
          </button>
        </div>
      </div>
    </header>
  );
}
