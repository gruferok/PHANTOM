import type { AuditFinding } from '../engine/types';

interface AuditReportViewProps {
  findings: AuditFinding[];
}

export function AuditReportView({ findings }: AuditReportViewProps) {
  return (
    <div className="space-y-6">
      <section className="bg-white border border-slate-200 rounded-xl p-6">
        <h1 className="text-2xl font-bold tracking-tight text-slate-900">
          Результаты ревью репозитория gruferok/PHANTOM
        </h1>
        <p className="mt-1 text-sm text-slate-600">
          Детальный разбор первопричин сбоев правил маршрутизации, последовательного перебора портов, неработающей паузы и потери прогресса тестирования.
        </p>

        <div className="mt-6 divide-y divide-slate-200 border border-slate-200 rounded-lg">
          {findings.map((item, idx) => (
            <article key={item.id} className="p-5 space-y-2.5">
              <div className="flex flex-wrap items-baseline justify-between gap-2">
                <h2 className="text-base font-semibold text-slate-900">
                  {String(idx + 1).padStart(2, '0')}. {item.title}
                </h2>
                <span
                  className={`text-xs font-semibold ${
                    item.severity === 'critical'
                      ? 'text-red-700'
                      : item.severity === 'high'
                        ? 'text-amber-700'
                        : 'text-slate-700'
                  }`}
                >
                  Критичность:{' '}
                  {item.severity === 'critical'
                    ? 'Критическая'
                    : item.severity === 'high'
                      ? 'Высокая'
                      : 'Средняя'}
                </span>
              </div>

              <div className="text-xs font-mono text-slate-600">
                Источник: {item.repoLocation}
              </div>

              <div className="grid grid-cols-1 lg:grid-cols-2 gap-4 pt-1 text-sm">
                <div>
                  <div className="text-xs font-semibold text-slate-500 mb-1">Первопричина</div>
                  <p className="text-slate-700 leading-relaxed">{item.rootCause}</p>
                </div>
                <div>
                  <div className="text-xs font-semibold text-emerald-700 mb-1">Внесённое исправление</div>
                  <p className="text-slate-700 leading-relaxed">{item.fixImplemented}</p>
                </div>
              </div>
            </article>
          ))}
        </div>
      </section>
    </div>
  );
}
