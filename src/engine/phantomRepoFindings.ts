import type { AuditFinding } from './types';

export const PHANTOM_AUDIT_FINDINGS: AuditFinding[] = [
  {
    id: 'audit-rule-cleanup-race',
    severity: 'critical',
    area: 'rules_ports',
    title: 'LocalRuleSet::Cleanup() обнуляет правила и гонка данных при reloadRules()',
    repoLocation: 'core/third_party/sing-box/route/rule/rule_set_local.go:96-122',
    rootCause:
      'Cleanup() сбрасывает s.rules = nil, если refs == 0 при старте ядра. При последующей горячей подмене через ReplaceRules набор правил остаётся пустым и ничего не матчит. Одновременно Match() и mergeableRule() читают s.rules без s.access.RLock(), пока fswatch reloadRules() перезаписывает срез под Lock().',
    fixImplemented:
      'Удержание счётчика ссылок (refs >= 1) для всех rule-set, используемых в динамических правилах, и атомарная замена с RLock-синхронизацией.',
  },
  {
    id: 'audit-direct-domains-loop',
    severity: 'critical',
    area: 'rules_ports',
    title: 'Рассинхрон пути phantom-direct-domains.json и петля маршрутизации в TUN с перебором портов по порядку',
    repoLocation: 'pc/src/configs/generate.cpp:395-400 + pc/src/sys/windows/NetGuard.cpp + core/third_party/sing-box/route/route.go',
    rootCause:
      'directDomainsRuleSetPath() ищет phantom-direct-domains.json в applicationDirPath(), тогда как сборка кладёт его в config/. При отвале bypass-правила исходящие соединения доменных прокси-серверов заворачиваются обратно в throne-tun (Wintun strict_route), порождая петлю и лавинообразное выделение последовательных эфемерных портов Windows (51420, 51421, 51422...) в логе.',
    fixImplemented:
      'Единая валидация резолва пути rule-set перед применением конфигурации, защита direct-egress доменов и блокировка петель TUN.',
  },
  {
    id: 'audit-port-toctou',
    severity: 'critical',
    area: 'rules_ports',
    title: 'TOCTOU-гонка при выделении портов в MkManyPorts() и ленивом старте Xray gate',
    repoLocation: 'pc/src/global/Utils.cpp:198-228 + core/server/internal/xray/gate.go:144-178 + core/server/server_rules.go',
    rootCause:
      'Utils::MkManyPorts() открывает N QTcpServer на порту 0 (Windows выдаёт последовательные порты) и сразу закрывает все сокеты до запуска ядра. Одновременно gate.go освобождает probe-порты перед ленивым запуском Xray, что даёт ECONNREFUSED и повторный перебор портов; кроме того, Makefile сборки ядра собирает без -tags phantom_fork_rules, из-за чего ReplaceRules попадает в заглушку.',
    fixImplemented:
      'Реестр эксклюзивных PortLease с удержанием резерва до биндинга и явная проверка поддержки ReplaceRules при hot-swap.',
  },
  {
    id: 'audit-pause-noop',
    severity: 'high',
    area: 'pause_resume',
    title: 'Кнопка «Пауза» не работает во время одиночных тестов Ping/Speed и внутри стадий пайплайна',
    repoLocation: 'pc/src/ui/mainWindow/mainwindow_setup.cpp:438-445, 1012-1043 + pc/src/ui/mainWindow/TestRunner.cpp + PipelineRunner.cpp:436',
    rootCause:
      'Обработчик menu_pause_testing вызывает только pipeline_request_pause() и pool_request_pause(), полностью игнорируя TestRunner (в TestRunner вообще нет pause/resume RPC). Даже внутри пайплайна DirectPingStage и SpeedFloorStage блокируются на QSemaphore::acquire() и не проверяют pauseRequested() до конца всей стадии.',
    fixImplemented:
      'Единая машина состояний для Ping, Speed и полного Pipeline с пошаговой проверкой флага паузы после каждого адреса и мгновенным переключением Pause/Resume.',
  },
  {
    id: 'audit-no-checkpoint',
    severity: 'high',
    area: 'persistence',
    title: 'Отсутствие сохранения прогресса тестирования при перезапуске программы',
    repoLocation: 'pc/src/testing/pipeline/PipelineRunner.cpp + pc/src/ui/mainWindow/TestRunner.cpp',
    rootCause:
      'Индекс текущей стадии, список оставшихся кандидатов и результаты sweep->decided хранятся только в оперативной памяти. При закрытии или сбое программы прогресс пропадает полностью.',
    fixImplemented:
      'Атомарное сохранение PipelineCheckpoint на диск после каждого проверенного адреса с автоматическим восстановлением и допроверкой остатка после перезапуска сервера.',
  },
  {
    id: 'audit-scheduler-drops',
    severity: 'high',
    area: 'scheduler',
    title: 'Потеря запланированных обновлений пула и проверок при коллизии блокировок',
    repoLocation: 'pc/src/ui/mainWindow/mainwindow_pipeline.cpp:184-199 + mainwindow_schedule.cpp:60-74 + mainwindow_pool.cpp',
    rootCause:
      'PoolUpdater не зарегистрирован в PeriodicRunner как регулярное расписание. А check_group_rechecks и check_group_auto_updates при любой занятости пайплайна записывают last = now до запуска и тихо выходят (return), пропуская весь интервал до следующего цикла.',
    fixImplemented:
      'Единый планировщик для Pool Updates и Pipeline Checks (интервал или ежедневное время HH:MM) с постановкой в очередь при занятости и фиксацией lastRunAt только после успешного завершения.',
  },
  {
    id: 'audit-db-markers-filter',
    severity: 'medium',
    area: 'db_markers',
    title: 'Критерии пайплайна склеены в одну колонку и не участвуют в фильтрации прокси',
    repoLocation: 'pc/src/ui/utils/ProfilesFilterProxyModel.cpp + ProfilesTableModel.cpp + pc/src/database/entities/Group.cpp:43-67',
    rootCause:
      'ProfileTestMarker пишет статусы в БД, но ProfilesFilterProxyModel фильтрует только по типу, host/port, имени и стране — ни по одному критерию тестирования фильтровать нельзя, а таблица склеивает всё в одну строку.',
    fixImplemented:
      'Матрица отдельных галочек-критериев в БД (Ping, Chain, Speed, AI Studio, YouTube, Telegram), многокритериальные фильтры и композитная сортировка по соответствию.',
  },
];
