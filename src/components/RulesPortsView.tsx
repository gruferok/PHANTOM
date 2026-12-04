import { AlertTriangle, CheckCircle2, Route, ShieldAlert, Wrench } from 'lucide-react';
import type { RuleAuditReport } from '../engine/rulesAndPorts';
import type {
  DiagnosticLogEntry,
  EngineSettings,
  PortLease,
  RoutingRuleSpec,
} from '../engine/types';

interface RulesPortsViewProps {
  routingRules: RoutingRuleSpec[];
  portLeases: PortLease[];
  settings: EngineSettings;
  ruleAudit: RuleAuditReport;
  logs: DiagnosticLogEntry[];
  activeRouteProfileName: string;
  busy: boolean;
  onOpenRouteProfile: () => void;
  onSimulateFault: () => void;
  onRemediate: () => void;
  onAllocatePorts: () => void;
  onReleaseLeases: () => void;
}

export function RulesPortsView({
  routingRules,
  portLeases,
  settings,
  ruleAudit,
  logs,
  activeRouteProfileName,
  busy,
  onOpenRouteProfile,
  onSimulateFault,
  onRemediate,
  onAllocatePorts,
  onReleaseLeases,
}: RulesPortsViewProps) {
  return (
    <div className="space-y-6">
      {/* Health Summary & Remediation Controls */}
      <section className="bg-white border border-slate-200 rounded-xl p-6" data-testid="rules-health-panel">
        <div className="flex flex-col lg:flex-row lg:items-center justify-between gap-4 pb-5 border-b border-slate-200">
          <div>
            <div className="flex items-center gap-2">
              {ruleAudit.healthy ? (
                <CheckCircle2 className="w-5 h-5 text-emerald-700" aria-hidden="true" />
              ) : (
                <ShieldAlert className="w-5 h-5 text-red-700" aria-hidden="true" />
              )}
              <h1 className="text-2xl font-bold tracking-tight text-slate-900">
                {ruleAudit.healthy
                  ? 'Правила маршрутизации и реестр портов стабильны'
                  : 'Обнаружен сбой правил и перебор эфемерных портов'}
              </h1>
            </div>
            <p className="mt-1 text-sm text-slate-600">
              Отвалившихся правил: <span className="font-mono tabular-nums font-semibold">{ruleAudit.droppedRulesCount}</span>
              {' · '}Петля TUN / перебор портов: <span className="font-semibold">{ruleAudit.sequentialPortStormDetected ? 'Да (сбой активен)' : 'Нет'}</span>
              {' · '}Атомарные PortLease: <span className="font-semibold">{settings.useFixedPortLease ? 'Включены' : 'Отключены'}</span>
            </p>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            <button
              type="button"
              onClick={onOpenRouteProfile}
              className="inline-flex items-center gap-1.5 px-3.5 py-2 text-xs font-medium bg-white border border-slate-300 text-slate-800 rounded-lg hover:bg-slate-50 whitespace-nowrap shrink-0"
            >
              <Route className="w-3.5 h-3.5 text-blue-700" aria-hidden="true" />
              <span>Правила профиля «{activeRouteProfileName}»</span>
            </button>
            <button
              type="button"
              onClick={onSimulateFault}
              disabled={busy}
              className="px-3.5 py-2 text-xs font-medium bg-white border border-red-300 text-red-700 rounded-lg hover:bg-red-50 whitespace-nowrap shrink-0"
            >
              Воспроизвести сбой PHANTOM
            </button>
            <button
              type="button"
              onClick={onRemediate}
              disabled={busy}
              className="inline-flex items-center gap-1.5 px-4 py-2 text-xs font-medium bg-blue-700 text-white rounded-lg hover:bg-blue-800 whitespace-nowrap shrink-0"
            >
              <Wrench className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Применить исправление</span>
            </button>
          </div>
        </div>

        {/* Detected Issues List */}
        {ruleAudit.issues.length > 0 && (
          <div className="mt-4 space-y-2.5">
            {ruleAudit.issues.map((issue, idx) => (
              <div
                key={`${issue.code}-${idx}`}
                className="p-3.5 rounded-lg bg-red-50/70 border border-red-200 flex items-start gap-3"
              >
                <AlertTriangle className="w-4 h-4 text-red-700 shrink-0 mt-0.5" aria-hidden="true" />
                <div>
                  <div className="text-sm font-semibold text-red-900">{issue.title}</div>
                  <p className="mt-0.5 text-xs text-red-800 leading-relaxed">{issue.detail}</p>
                </div>
              </div>
            ))}
          </div>
        )}

        {/* Routing Rules Table */}
        <div className="mt-5 overflow-x-auto">
          <table className="w-full text-left border-collapse">
            <thead>
              <tr className="bg-slate-50 border-b border-slate-200 text-xs font-semibold text-slate-600">
                <th className="py-2.5 px-4">Приор.</th>
                <th className="py-2.5 px-3">Правило / Rule-Set</th>
                <th className="py-2.5 px-3">Outbound</th>
                <th className="py-2.5 px-3 text-right">Refs</th>
                <th className="py-2.5 px-3">Резолв пути</th>
                <th className="py-2.5 px-3">Состояние</th>
              </tr>
            </thead>
            <tbody className="divide-y divide-slate-100 text-sm">
              {routingRules.map((rule) => (
                <tr key={rule.id}>
                  <td className="py-2.5 px-4 font-mono tabular-nums text-xs text-slate-600">
                    {rule.priority}
                  </td>
                  <td className="py-2.5 px-3 font-mono text-xs text-slate-900">
                    {rule.matcherType}: {rule.matcherValue}
                  </td>
                  <td className="py-2.5 px-3 font-mono text-xs text-slate-700">{rule.outbound}</td>
                  <td className="py-2.5 px-3 text-right font-mono tabular-nums text-xs text-slate-700">
                    {rule.ruleSetRefCount}
                  </td>
                  <td className="py-2.5 px-3 font-mono text-xs text-slate-600">
                    {rule.ruleSetPathResolved}
                  </td>
                  <td className="py-2.5 px-3 text-xs font-medium whitespace-nowrap">
                    {rule.ruleSetLoaded && rule.ruleSetRefCount > 0 ? (
                      <span className="text-emerald-700">Загружено и защищено</span>
                    ) : (
                      <span className="text-red-700">Сброшено (rules = nil)</span>
                    )}
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      </section>

      {/* Atomic Port Lease Registry */}
      <section className="bg-white border border-slate-200 rounded-xl p-6">
        <div className="flex flex-col sm:flex-row sm:items-center justify-between gap-3 pb-4 border-b border-slate-200">
          <div>
            <h2 className="text-lg font-semibold text-slate-900">
              Реестр эксклюзивных портов (PortLease)
            </h2>
            <p className="mt-0.5 text-xs text-slate-600">
              Порты удерживаются привязанной бронью до передачи сокета в sing-box/xray, исключая TOCTOU-гонку в MkManyPorts().
            </p>
          </div>
          <div className="flex items-center gap-2">
            <button
              type="button"
              onClick={onAllocatePorts}
              disabled={busy}
              className="px-3 py-1.5 text-xs font-medium bg-white border border-slate-300 text-slate-800 rounded-lg hover:bg-slate-50 whitespace-nowrap"
            >
              Выделить +3 порта
            </button>
            <button
              type="button"
              onClick={onReleaseLeases}
              disabled={busy}
              className="px-3 py-1.5 text-xs font-medium bg-white border border-slate-300 text-slate-700 rounded-lg hover:bg-slate-50 whitespace-nowrap"
            >
              Освободить тестовые
            </button>
          </div>
        </div>

        <div className="mt-4 overflow-x-auto">
          <table className="w-full text-left border-collapse">
            <thead>
              <tr className="bg-slate-50 border-b border-slate-200 text-xs font-semibold text-slate-600">
                <th className="py-2 px-4">Порт</th>
                <th className="py-2 px-3">Назначение</th>
                <th className="py-2 px-3">Владелец</th>
                <th className="py-2 px-3">Состояние брони</th>
              </tr>
            </thead>
            <tbody className="divide-y divide-slate-100 text-sm">
              {portLeases.map((lease) => (
                <tr key={`${lease.port}-${lease.ownerId}`}>
                  <td className="py-2 px-4 font-mono tabular-nums font-semibold text-slate-900">
                    :{lease.port}
                  </td>
                  <td className="py-2 px-3 font-mono text-xs text-slate-700">{lease.purpose}</td>
                  <td className="py-2 px-3 font-mono text-xs text-slate-600">{lease.ownerId}</td>
                  <td className="py-2 px-3 text-xs font-medium text-emerald-700">
                    {lease.state === 'active_listening' ? 'Слушает сокет' : 'Удержано (bound)'}
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      </section>

      {/* Real Event Log */}
      <section className="bg-white border border-slate-200 rounded-xl p-6">
        <h2 className="text-lg font-semibold text-slate-900 mb-3">Журнал событий ядра и пайплайна</h2>
        <div className="border border-slate-200 rounded-lg divide-y divide-slate-100 max-h-72 overflow-y-auto">
          {logs.map((entry) => (
            <div key={entry.id} className="px-4 py-2 text-xs flex items-baseline gap-3">
              <span className="font-mono tabular-nums text-slate-400 shrink-0">
                {new Date(entry.timestamp).toLocaleTimeString('ru-RU')}
              </span>
              <span
                className={`font-mono uppercase text-[11px] font-semibold shrink-0 ${
                  entry.level === 'error'
                    ? 'text-red-700'
                    : entry.level === 'warn'
                      ? 'text-amber-700'
                      : 'text-slate-600'
                }`}
              >
                {entry.subsystem}
              </span>
              <span className="text-slate-800">{entry.message}</span>
            </div>
          ))}
        </div>
      </section>
    </div>
  );
}
