import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import {
  AlertTriangle,
  ArrowDown,
  ArrowUp,
  Copy,
  Download,
  FileJson,
  Plus,
  Route,
  Trash2,
  X,
} from 'lucide-react';
import type {
  ProfileAddress,
  RouteProfile,
  RouteProfileRule,
  RouteProfileRuleAttributeKey,
} from '../engine/types';

interface RouteProfileModalProps {
  open: boolean;
  routeProfiles: RouteProfile[];
  activeRouteProfileId: string;
  serverProfiles: ProfileAddress[];
  busy: boolean;
  onClose: () => void;
  onSave: (id: string, payload: Partial<RouteProfile>) => Promise<void>;
  onActivateProfile: (id: string) => Promise<void>;
  onDeleteProfile: (id: string) => Promise<void>;
}

type ModalTab = 'general' | 'quick' | 'advanced';

const ATTRIBUTE_DEFS: Array<{
  key: RouteProfileRuleAttributeKey;
  label: string;
  kind: 'list' | 'port_list' | 'ip_version' | 'boolean';
  placeholder?: string;
}> = [
  { key: 'ip_version', label: 'ip_version', kind: 'ip_version' },
  { key: 'network', label: 'network', kind: 'list', placeholder: 'tcp, udp' },
  { key: 'protocol', label: 'protocol', kind: 'list', placeholder: 'dns, http, tls, quic' },
  { key: 'inbound', label: 'inbound', kind: 'list', placeholder: 'tun-in, mixed-in' },
  { key: 'domain', label: 'domain', kind: 'list', placeholder: 'example.com, api.service.io' },
  { key: 'domain_suffix', label: 'domain_suffix', kind: 'list', placeholder: '.ru, aistudio.google.com' },
  { key: 'domain_keyword', label: 'domain_keyword', kind: 'list', placeholder: 'google, openai' },
  { key: 'domain_regex', label: 'domain_regex', kind: 'list', placeholder: '^.*\\.googlevideo\\.com$' },
  { key: 'rule_set', label: 'rule_set', kind: 'list', placeholder: 'phantom-direct-domains, geoip-ru' },
  { key: 'ip_cidr', label: 'ip_cidr', kind: 'list', placeholder: '224.0.0.0/4, 10.0.0.0/8' },
  { key: 'ip_is_private', label: 'ip_is_private', kind: 'boolean' },
  { key: 'port', label: 'port', kind: 'port_list', placeholder: '53, 80, 443' },
  { key: 'process_name', label: 'process_name', kind: 'list', placeholder: 'chrome.exe, firefox' },
];

function ruleToSingBoxObject(rule: RouteProfileRule): Record<string, unknown> {
  const obj: Record<string, unknown> = {};
  if (rule.action && rule.action !== 'route') {
    obj.action = rule.action;
  }
  if (rule.ip_version) obj.ip_version = Number(rule.ip_version);
  if (rule.network?.length) obj.network = rule.network;
  if (rule.protocol?.length) obj.protocol = rule.protocol;
  if (rule.inbound?.length) obj.inbound = rule.inbound;
  if (rule.domain?.length) obj.domain = rule.domain;
  if (rule.domain_suffix?.length) obj.domain_suffix = rule.domain_suffix;
  if (rule.domain_keyword?.length) obj.domain_keyword = rule.domain_keyword;
  if (rule.domain_regex?.length) obj.domain_regex = rule.domain_regex;
  if (rule.rule_set?.length) obj.rule_set = rule.rule_set;
  if (rule.ip_cidr?.length) obj.ip_cidr = rule.ip_cidr;
  if (rule.ip_is_private !== undefined) obj.ip_is_private = rule.ip_is_private;
  if (rule.port?.length) obj.port = rule.port;
  if (rule.process_name?.length) obj.process_name = rule.process_name;
  if (rule.action === 'route') {
    obj.outbound = rule.outbound || 'proxy';
  }
  return obj;
}

function formatRulePreview(rule: RouteProfileRule | null): string {
  if (!rule) return '{}';
  return JSON.stringify(ruleToSingBoxObject(rule), null, 2);
}

function buildRouteExportJson(finalOutbound: string, rules: RouteProfileRule[]): string {
  return JSON.stringify(
    {
      route: {
        rules: rules.map((r) => ruleToSingBoxObject(r)),
        final: finalOutbound || 'proxy',
      },
    },
    null,
    2,
  );
}

function parseListInput(raw: string): string[] {
  return raw
    .split(/[\n,]+/)
    .map((s) => s.trim())
    .filter(Boolean);
}

function parsePortListInput(raw: string): number[] {
  return raw
    .split(/[\n,]+/)
    .map((s) => Number(s.trim()))
    .filter((n) => Number.isInteger(n) && n >= 1 && n <= 65535);
}

export function RouteProfileModal({
  open,
  routeProfiles,
  activeRouteProfileId,
  serverProfiles,
  busy,
  onClose,
  onSave,
  onActivateProfile,
  onDeleteProfile,
}: RouteProfileModalProps) {
  const currentProfile = useMemo(
    () =>
      routeProfiles.find((rp) => rp.id === activeRouteProfileId) ??
      routeProfiles[0] ?? {
        id: 'route-default',
        name: 'Default',
        finalOutbound: 'proxy',
        active: true,
        rules: [],
        updatedAt: new Date().toISOString(),
      },
    [routeProfiles, activeRouteProfileId],
  );

  const [tab, setTab] = useState<ModalTab>('advanced');
  const [draftName, setDraftName] = useState(currentProfile.name);
  const [draftFinal, setDraftFinal] = useState(currentProfile.finalOutbound);
  const [draftRules, setDraftRules] = useState<RouteProfileRule[]>(currentProfile.rules);
  const [selectedRuleId, setSelectedRuleId] = useState<string | null>(
    currentProfile.rules[0]?.id ?? null,
  );
  const [rawAttrDrafts, setRawAttrDrafts] = useState<Record<string, string>>({});
  const [showImportJson, setShowImportJson] = useState(false);
  const [importJsonText, setImportJsonText] = useState('');
  const [importError, setImportError] = useState<string | null>(null);
  const [quickServerId, setQuickServerId] = useState(serverProfiles[0]?.id ?? '');
  const [quickDomain, setQuickDomain] = useState('');
  const [savedNotice, setSavedNotice] = useState<string | null>(null);
  const [pendingDiscardAction, setPendingDiscardAction] = useState<
    { type: 'close' } | { type: 'activate'; id: string } | { type: 'create' } | null
  >(null);

  const lastSyncedKeyRef = useRef<string | null>(null);

  useEffect(() => {
    if (!open) {
      lastSyncedKeyRef.current = null;
      setPendingDiscardAction(null);
      setSavedNotice(null);
      return;
    }
    const syncKey = `${currentProfile.id}`;
    if (lastSyncedKeyRef.current === syncKey) return;
    lastSyncedKeyRef.current = syncKey;

    setTab('advanced');
    setDraftName(currentProfile.name);
    setDraftFinal(currentProfile.finalOutbound);
    setDraftRules(currentProfile.rules);
    setSelectedRuleId(currentProfile.rules[0]?.id ?? null);
    setRawAttrDrafts({});
    setShowImportJson(false);
    setImportError(null);
    setPendingDiscardAction(null);
  }, [open, currentProfile]);

  useEffect(() => {
    if (serverProfiles.length === 0) {
      setQuickServerId('');
      return;
    }
    if (!serverProfiles.some((s) => s.id === quickServerId)) {
      setQuickServerId(serverProfiles[0].id);
    }
  }, [serverProfiles, quickServerId]);

  const savedSnapshot = useMemo(
    () =>
      JSON.stringify({
        name: currentProfile.name,
        final: currentProfile.finalOutbound,
        rules: currentProfile.rules,
      }),
    [currentProfile.name, currentProfile.finalOutbound, currentProfile.rules],
  );

  const draftSnapshot = useMemo(
    () =>
      JSON.stringify({
        name: draftName.trim() || currentProfile.name,
        final: draftFinal,
        rules: draftRules,
      }),
    [draftName, currentProfile.name, draftFinal, draftRules],
  );

  const isDirty = draftSnapshot !== savedSnapshot;

  const requestClose = useCallback(() => {
    if (isDirty) {
      setPendingDiscardAction({ type: 'close' });
      return;
    }
    onClose();
  }, [isDirty, onClose]);

  useEffect(() => {
    if (!open) return;
    const onKeyDown = (e: KeyboardEvent) => {
      if (e.key === 'Escape') requestClose();
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  }, [open, requestClose]);

  if (!open) return null;

  const selectedIndex = draftRules.findIndex((r) => r.id === selectedRuleId);
  const selectedRule = selectedIndex >= 0 ? draftRules[selectedIndex] : null;

  const updateSelectedRule = (updater: (rule: RouteProfileRule) => RouteProfileRule) => {
    if (!selectedRule) return;
    setDraftRules((prev) => prev.map((r) => (r.id === selectedRule.id ? updater(r) : r)));
  };

  const handleAddRule = () => {
    const created: RouteProfileRule = {
      id: `rp-${Date.now()}-${Math.random().toString(36).slice(2, 5)}`,
      name: `custom rule ${draftRules.length + 1}`,
      action: 'route',
      outbound: 'proxy',
      domain_suffix: ['example.com'],
    };
    setDraftRules((prev) => [...prev, created]);
    setSelectedRuleId(created.id);
  };

  const handleMoveRule = (delta: -1 | 1) => {
    if (selectedIndex < 0) return;
    const target = selectedIndex + delta;
    if (target < 0 || target >= draftRules.length) return;
    const next = [...draftRules];
    const [item] = next.splice(selectedIndex, 1);
    next.splice(target, 0, item);
    setDraftRules(next);
  };

  const handleDeleteRule = () => {
    if (selectedIndex < 0) return;
    const next = draftRules.filter((_, idx) => idx !== selectedIndex);
    setDraftRules(next);
    const nextSelected = next[Math.min(selectedIndex, next.length - 1)]?.id ?? null;
    setSelectedRuleId(nextSelected);
  };

  const handleImportJson = () => {
    setImportError(null);
    try {
      const parsed = JSON.parse(importJsonText) as unknown;
      const items = Array.isArray(parsed) ? parsed : [parsed];
      const imported: RouteProfileRule[] = items.map((raw, idx) => {
        const obj = (raw ?? {}) as Record<string, unknown>;
        const action =
          obj.action === 'hijack-dns' || obj.action === 'sniff' || obj.action === 'reject'
            ? obj.action
            : 'route';
        const outbound = typeof obj.outbound === 'string' && obj.outbound ? obj.outbound : 'proxy';
        const rule: RouteProfileRule = {
          id: `rp-imp-${Date.now()}-${idx}`,
          name:
            typeof obj.name === 'string' && obj.name.trim()
              ? obj.name.trim()
              : `imported-${draftRules.length + idx + 1}`,
          action,
          outbound,
        };
        if (obj.ip_version === 4 || obj.ip_version === '4') rule.ip_version = '4';
        if (obj.ip_version === 6 || obj.ip_version === '6') rule.ip_version = '6';
        if (Array.isArray(obj.network)) rule.network = obj.network.map(String);
        if (Array.isArray(obj.protocol)) rule.protocol = obj.protocol.map(String);
        if (Array.isArray(obj.inbound)) rule.inbound = obj.inbound.map(String);
        if (Array.isArray(obj.domain)) rule.domain = obj.domain.map(String);
        if (Array.isArray(obj.domain_suffix)) rule.domain_suffix = obj.domain_suffix.map(String);
        if (Array.isArray(obj.domain_keyword)) rule.domain_keyword = obj.domain_keyword.map(String);
        if (Array.isArray(obj.domain_regex)) rule.domain_regex = obj.domain_regex.map(String);
        if (Array.isArray(obj.rule_set)) rule.rule_set = obj.rule_set.map(String);
        if (Array.isArray(obj.ip_cidr)) rule.ip_cidr = obj.ip_cidr.map(String);
        if (typeof obj.ip_is_private === 'boolean') rule.ip_is_private = obj.ip_is_private;
        if (Array.isArray(obj.port)) rule.port = obj.port.map(Number).filter((n) => Number.isFinite(n));
        if (Array.isArray(obj.process_name)) rule.process_name = obj.process_name.map(String);
        return rule;
      });
      setDraftRules((prev) => [...prev, ...imported]);
      if (imported[0]) setSelectedRuleId(imported[0].id);
      setImportJsonText('');
      setShowImportJson(false);
    } catch {
      setImportError('Некорректный JSON. Вставьте объект правила или массив правил sing-box.');
    }
  };

  const toggleAttribute = (key: RouteProfileRuleAttributeKey, checked: boolean) => {
    if (!selectedRule) return;
    updateSelectedRule((rule) => {
      const next = { ...rule };
      if (!checked) {
        delete next[key];
        return next;
      }
      if (key === 'ip_version') next.ip_version = '4';
      else if (key === 'ip_is_private') next.ip_is_private = true;
      else if (key === 'port') next.port = [443];
      else next[key] = [];
      return next;
    });
  };

  const addQuickRule = (rule: Omit<RouteProfileRule, 'id'>) => {
    const created: RouteProfileRule = {
      ...rule,
      id: `rp-q-${Date.now()}-${Math.random().toString(36).slice(2, 5)}`,
    };
    setDraftRules((prev) => [...prev, created]);
    setSelectedRuleId(created.id);
    setTab('advanced');
  };

  const saveCurrentDraft = async () => {
    const cleanName = draftName.trim() || currentProfile.name;
    if (cleanName !== draftName) setDraftName(cleanName);
    await onSave(currentProfile.id, {
      name: cleanName,
      finalOutbound: draftFinal,
      active: true,
      rules: draftRules,
    });
  };

  const handleSave = async () => {
    await saveCurrentDraft();
    onClose();
  };

  const handleApplyWithoutClose = async () => {
    await saveCurrentDraft();
    setSavedNotice('Изменения применены');
    setTimeout(() => setSavedNotice(null), 2200);
  };

  const createNewProfile = async () => {
    const newId = `route-${Date.now().toString(36)}`;
    const newName = `Profile ${routeProfiles.length + 1}`;
    await onSave(newId, {
      name: newName,
      finalOutbound: 'proxy',
      active: true,
      rules: [],
    });
  };

  const handleDuplicateProfile = async () => {
    const newId = `route-${Date.now().toString(36)}`;
    const clonedRules = draftRules.map((r, idx) => ({
      ...r,
      id: `rp-${Date.now().toString(36)}-${idx}`,
    }));
    await onSave(newId, {
      name: `${draftName.trim() || currentProfile.name} (копия)`,
      finalOutbound: draftFinal,
      active: true,
      rules: clonedRules,
    });
  };

  const handleExportProfileJson = async (mode: 'copy' | 'download') => {
    const json = buildRouteExportJson(draftFinal, draftRules);
    if (mode === 'copy') {
      try {
        await navigator.clipboard.writeText(json);
        setSavedNotice('JSON профиля скопирован');
        setTimeout(() => setSavedNotice(null), 2200);
      } catch {
        setSavedNotice('Ошибка доступа к буферу обмена');
      }
      return;
    }
    const blob = new Blob([json], { type: 'application/json;charset=utf-8' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    const slug = (draftName.trim() || currentProfile.name).toLowerCase().replace(/[^a-z0-9а-яё_-]+/gi, '-');
    a.download = `phantom-route-${slug || 'profile'}.json`;
    document.body.appendChild(a);
    a.click();
    a.remove();
    URL.revokeObjectURL(url);
  };

  const executePendingAction = async (saveFirst: boolean) => {
    const action = pendingDiscardAction;
    if (!action) return;
    if (saveFirst) {
      await saveCurrentDraft();
    }
    setPendingDiscardAction(null);
    if (action.type === 'close') {
      onClose();
    } else if (action.type === 'activate') {
      await onActivateProfile(action.id);
    } else if (action.type === 'create') {
      await createNewProfile();
    }
  };

  return (
    <div
      className="fixed inset-0 z-50 flex items-center justify-center bg-slate-900/50 backdrop-blur-[1px] p-3 sm:p-5"
      role="dialog"
      aria-modal="true"
      aria-labelledby="route-profile-modal-title"
      data-testid="route-profile-modal"
      onMouseDown={(e) => {
        if (e.target === e.currentTarget) requestClose();
      }}
    >
      <div className="bg-white border border-slate-200 rounded-xl shadow-2xl w-full max-w-5xl max-h-[92vh] flex flex-col overflow-hidden">
        {/* Modal Header */}
        <div className="px-5 py-3.5 border-b border-slate-200 flex flex-wrap items-center justify-between gap-3 bg-slate-50/70">
          <div className="flex items-center gap-2.5 min-w-0">
            <Route className="w-4 h-4 text-blue-700 shrink-0" aria-hidden="true" />
            <h2
              id="route-profile-modal-title"
              className="text-base font-bold text-slate-900 truncate"
            >
              Правила текущего профиля маршрутизации: {currentProfile.name}
            </h2>
            <span className="px-2 py-0.5 text-[11px] font-semibold bg-emerald-50 text-emerald-700 border border-emerald-200 rounded shrink-0">
              Активный
            </span>
            {isDirty && (
              <span
                className="px-2 py-0.5 text-[11px] font-semibold bg-amber-50 text-amber-800 border border-amber-300 rounded shrink-0"
                data-testid="route-dirty-badge"
              >
                Есть несохранённые изменения
              </span>
            )}
          </div>

          <div className="flex flex-wrap items-center gap-1.5 shrink-0">
            <select
              aria-label="Выбрать профиль маршрутизации"
              value={currentProfile.id}
              onChange={(e) => {
                const nextId = e.target.value;
                if (nextId === currentProfile.id) return;
                if (isDirty) {
                  setPendingDiscardAction({ type: 'activate', id: nextId });
                } else {
                  void onActivateProfile(nextId);
                }
              }}
              disabled={busy}
              className="px-2.5 py-1 text-xs border border-slate-300 rounded-lg bg-white text-slate-800 max-w-[150px]"
            >
              {routeProfiles.map((rp) => (
                <option key={rp.id} value={rp.id}>
                  {rp.name}
                </option>
              ))}
            </select>
            <button
              type="button"
              disabled={busy}
              onClick={() => {
                if (isDirty) {
                  setPendingDiscardAction({ type: 'create' });
                } else {
                  void createNewProfile();
                }
              }}
              title="Создать новый профиль маршрутизации"
              className="inline-flex items-center gap-1 px-2.5 py-1 text-xs font-medium border border-slate-300 rounded-lg bg-white hover:bg-slate-100 text-slate-800 disabled:opacity-45 whitespace-nowrap"
            >
              <Plus className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Новый профиль</span>
            </button>
            <button
              type="button"
              disabled={busy}
              onClick={() => void handleDuplicateProfile()}
              title="Дублировать текущий профиль со всеми правилами"
              className="inline-flex items-center gap-1 px-2.5 py-1 text-xs font-medium border border-slate-300 rounded-lg bg-white hover:bg-slate-100 text-slate-800 disabled:opacity-45 whitespace-nowrap"
            >
              <Copy className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Дублировать</span>
            </button>
            <button
              type="button"
              onClick={() => void handleExportProfileJson('download')}
              title="Скачать JSON маршрутизации (sing-box)"
              className="inline-flex items-center gap-1 px-2.5 py-1 text-xs font-medium border border-slate-300 rounded-lg bg-white hover:bg-slate-100 text-slate-800 whitespace-nowrap"
            >
              <Download className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Экспорт JSON</span>
            </button>
            {routeProfiles.length > 1 && (
              <button
                type="button"
                disabled={busy}
                onClick={() => void onDeleteProfile(currentProfile.id)}
                title="Удалить выбранный профиль маршрутизации"
                aria-label={`Удалить профиль ${currentProfile.name}`}
                className="p-1 text-slate-400 hover:text-red-700 rounded-md hover:bg-red-50 disabled:opacity-40"
              >
                <Trash2 className="w-3.5 h-3.5" aria-hidden="true" />
              </button>
            )}
            <button
              type="button"
              onClick={requestClose}
              aria-label="Закрыть окно правил профиля"
              className="p-1 text-slate-500 hover:text-slate-900 rounded-md hover:bg-slate-200/70"
            >
              <X className="w-4 h-4" aria-hidden="true" />
            </button>
          </div>
        </div>

        {/* Unsaved Changes Confirmation Banner */}
        {pendingDiscardAction && (
          <div
            className="px-5 py-2.5 bg-amber-50 border-b border-amber-200 flex flex-wrap items-center justify-between gap-2 text-xs"
            data-testid="route-dirty-guard"
          >
            <div className="flex items-center gap-2 font-medium text-amber-900">
              <AlertTriangle className="w-4 h-4 text-amber-700 shrink-0" aria-hidden="true" />
              <span>Есть несохранённые правки в профиле «{currentProfile.name}». Сохранить перед переходом?</span>
            </div>
            <div className="flex items-center gap-1.5">
              <button
                type="button"
                disabled={busy}
                onClick={() => void executePendingAction(true)}
                className="px-2.5 py-1 text-xs font-medium bg-blue-700 text-white rounded-md hover:bg-blue-800 disabled:opacity-45"
              >
                Сохранить и продолжить
              </button>
              <button
                type="button"
                disabled={busy}
                onClick={() => void executePendingAction(false)}
                className="px-2.5 py-1 text-xs font-medium bg-white border border-red-300 text-red-700 rounded-md hover:bg-red-50 disabled:opacity-45"
              >
                Сбросить правки
              </button>
              <button
                type="button"
                onClick={() => setPendingDiscardAction(null)}
                className="px-2.5 py-1 text-xs font-medium bg-white border border-slate-300 text-slate-700 rounded-md hover:bg-slate-100"
              >
                Вернуться
              </button>
            </div>
          </div>
        )}

        {/* Scrollable Body */}
        <div className="p-5 overflow-y-auto space-y-4 flex-1">
          {/* Основное */}
          <section className="border border-slate-200 rounded-lg p-3.5 bg-slate-50/50 space-y-2.5">
            <div className="text-xs font-semibold text-slate-700">Основное</div>
            <div className="grid grid-cols-1 sm:grid-cols-2 gap-3">
              <div>
                <label htmlFor="rp-name" className="block text-[11px] font-medium text-slate-600 mb-1">
                  Название
                </label>
                <input
                  id="rp-name"
                  type="text"
                  value={draftName}
                  onChange={(e) => setDraftName(e.target.value)}
                  className="w-full px-3 py-1.5 text-xs font-medium border border-slate-300 rounded-lg bg-white text-slate-900"
                />
              </div>
              <div>
                <label htmlFor="rp-final" className="block text-[11px] font-medium text-slate-600 mb-1">
                  Outbound по умолчанию
                </label>
                <select
                  id="rp-final"
                  value={draftFinal}
                  onChange={(e) => setDraftFinal(e.target.value)}
                  className="w-full px-3 py-1.5 text-xs font-mono border border-slate-300 rounded-lg bg-white text-slate-900"
                >
                  <option value="proxy">proxy</option>
                  <option value="direct">direct</option>
                  <option value="block">block</option>
                  {serverProfiles.map((srv) => (
                    <option key={srv.id} value={`server:${srv.id}`}>
                      server: [{srv.groupName}] {srv.name}
                    </option>
                  ))}
                </select>
              </div>
            </div>
          </section>

          {/* 3 Dialog Tabs matching PHANTOM PC */}
          <div className="flex items-center gap-1.5 border-b border-slate-200 pb-2">
            {(
              [
                ['general', 'Основные настройки'],
                ['quick', 'Быстрое добавление'],
                ['advanced', 'Дополнительно'],
              ] as Array<[ModalTab, string]>
            ).map(([id, label]) => (
              <button
                key={id}
                type="button"
                onClick={() => setTab(id)}
                className={`px-3 py-1.5 text-xs font-medium rounded-lg border transition-colors ${
                  tab === id
                    ? 'bg-blue-50 border-blue-300 text-blue-800'
                    : 'bg-white border-slate-200 text-slate-600 hover:bg-slate-50'
                }`}
              >
                {label}
              </button>
            ))}
            <span className="ml-auto text-xs text-slate-500 font-mono tabular-nums">
              Правил: {draftRules.length}
            </span>
          </div>

          {tab === 'general' && (
            <section className="border border-slate-200 rounded-lg p-4 space-y-3 text-xs text-slate-700">
              <div className="font-semibold text-slate-900">
                Сводка активного профиля «{draftName || currentProfile.name}»
              </div>
              <p>
                Трафик, не совпавший ни с одним правилом списка, направляется в{' '}
                <code className="font-mono bg-slate-100 px-1.5 py-0.5 rounded text-slate-900">
                  {draftFinal}
                </code>
                .
              </p>
              <div className="grid grid-cols-1 sm:grid-cols-2 gap-2.5 pt-1">
                <div className="p-3 rounded-lg bg-slate-50 border border-slate-200">
                  <div className="font-medium text-slate-900">Правил в цепочке</div>
                  <div className="mt-0.5 font-mono text-lg font-bold text-blue-700">
                    {draftRules.length}
                  </div>
                </div>
                <div className="p-3 rounded-lg bg-slate-50 border border-slate-200">
                  <div className="font-medium text-slate-900">Обновлён</div>
                  <div className="mt-0.5 font-mono text-xs text-slate-600">
                    {new Date(currentProfile.updatedAt).toLocaleString('ru-RU')}
                  </div>
                </div>
              </div>
            </section>
          )}

          {tab === 'quick' && (
            <section className="border border-slate-200 rounded-lg p-4 space-y-4 text-xs">
              <div>
                <div className="font-semibold text-slate-900 mb-2">
                  Быстрые пресеты правил PHANTOM
                </div>
                <div className="flex flex-wrap gap-2">
                  <button
                    type="button"
                    onClick={() =>
                      addQuickRule({
                        name: 'direct domains',
                        action: 'route',
                        outbound: 'direct',
                        rule_set: ['phantom-direct-domains'],
                      })
                    }
                    className="px-3 py-1.5 border border-slate-300 rounded-lg bg-white hover:bg-slate-50 font-medium text-slate-800"
                  >
                    + direct domains → direct
                  </button>
                  <button
                    type="button"
                    onClick={() =>
                      addQuickRule({
                        name: 'google ai studio',
                        action: 'route',
                        outbound: 'proxy',
                        domain_suffix: ['aistudio.google.com', 'generativelanguage.googleapis.com'],
                      })
                    }
                    className="px-3 py-1.5 border border-slate-300 rounded-lg bg-white hover:bg-slate-50 font-medium text-slate-800"
                  >
                    + google ai studio → proxy
                  </button>
                  <button
                    type="button"
                    onClick={() =>
                      addQuickRule({
                        name: 'local networks -> direct',
                        action: 'route',
                        outbound: 'direct',
                        ip_is_private: true,
                      })
                    }
                    className="px-3 py-1.5 border border-slate-300 rounded-lg bg-white hover:bg-slate-50 font-medium text-slate-800"
                  >
                    + local networks → direct
                  </button>
                  <button
                    type="button"
                    onClick={() =>
                      addQuickRule({
                        name: 'dns-hijack',
                        action: 'hijack-dns',
                        outbound: 'dns-out',
                        protocol: ['dns'],
                      })
                    }
                    className="px-3 py-1.5 border border-slate-300 rounded-lg bg-white hover:bg-slate-50 font-medium text-slate-800"
                  >
                    + dns-hijack
                  </button>
                </div>
              </div>

              <div className="pt-3 border-t border-slate-200 space-y-2">
                <div className="font-semibold text-slate-900">
                  Направить домен через конкретный сервер (quick rule)
                </div>
                <div className="flex flex-col sm:flex-row gap-2">
                  <input
                    type="text"
                    value={quickDomain}
                    onChange={(e) => setQuickDomain(e.target.value)}
                    placeholder="Домен (например: gemini.google.com)"
                    className="flex-1 px-3 py-1.5 border border-slate-300 rounded-lg bg-white text-slate-900 font-mono"
                  />
                  <select
                    value={quickServerId}
                    onChange={(e) => setQuickServerId(e.target.value)}
                    className="px-3 py-1.5 border border-slate-300 rounded-lg bg-white text-slate-900 max-w-xs"
                  >
                    {serverProfiles.map((srv) => (
                      <option key={srv.id} value={srv.id}>
                        [{srv.groupName}] {srv.name}
                      </option>
                    ))}
                  </select>
                  <button
                    type="button"
                    onClick={() => {
                      const srv = serverProfiles.find((s) => s.id === quickServerId);
                      const dom = quickDomain.trim() || 'example.com';
                      addQuickRule({
                        name: `quick: [${srv?.groupName ?? 'PHANTOM'}] ${srv?.name ?? 'node'}`,
                        action: 'route',
                        outbound: srv ? `server:${srv.id}` : 'proxy',
                        domain_suffix: [dom],
                      });
                      setQuickDomain('');
                    }}
                    className="px-3.5 py-1.5 bg-blue-700 text-white font-medium rounded-lg hover:bg-blue-800 whitespace-nowrap"
                  >
                    Добавить в правила
                  </button>
                </div>
              </div>
            </section>
          )}

          {tab === 'advanced' && (
            <div className="space-y-4">
              {/* Правила + Предпросмотр */}
              <div className="grid grid-cols-1 lg:grid-cols-12 gap-4">
                <div className="lg:col-span-7 border border-slate-200 rounded-lg p-3 bg-white space-y-2.5">
                  <div className="text-xs font-semibold text-slate-700">Правила</div>
                  <div className="border border-slate-200 rounded-lg divide-y divide-slate-100 max-h-56 overflow-y-auto">
                    {draftRules.length === 0 ? (
                      <div className="p-4 text-xs text-slate-500 text-center">
                        Список правил пуст. Нажмите «Новый» или «Импорт JSON».
                      </div>
                    ) : (
                      draftRules.map((r, idx) => {
                        const active = r.id === selectedRuleId;
                        return (
                          <button
                            key={r.id}
                            type="button"
                            onClick={() => setSelectedRuleId(r.id)}
                            className={`w-full text-left px-3 py-1.5 text-xs flex items-center justify-between gap-2 transition-colors ${
                              active
                                ? 'bg-blue-50 text-blue-900 font-semibold'
                                : 'hover:bg-slate-50 text-slate-800'
                            }`}
                          >
                            <span className="truncate">
                              <span className="font-mono text-slate-400 mr-2">
                                {String(idx + 1).padStart(2, '0')}.
                              </span>
                              {r.name}
                            </span>
                            <span className="font-mono text-[11px] text-slate-500 shrink-0">
                              {r.action === 'route' ? r.outbound : r.action}
                            </span>
                          </button>
                        );
                      })
                    )}
                  </div>

                  <div className="flex flex-wrap items-center gap-1.5">
                    <button
                      type="button"
                      onClick={handleAddRule}
                      className="inline-flex items-center gap-1 px-2.5 py-1 text-xs font-medium border border-slate-300 rounded-md bg-white hover:bg-slate-50 text-slate-800"
                    >
                      <Plus className="w-3.5 h-3.5" aria-hidden="true" />
                      <span>Новый</span>
                    </button>
                    <button
                      type="button"
                      onClick={() => handleMoveRule(-1)}
                      disabled={selectedIndex <= 0}
                      className="inline-flex items-center gap-1 px-2.5 py-1 text-xs font-medium border border-slate-300 rounded-md bg-white hover:bg-slate-50 text-slate-800 disabled:opacity-40"
                    >
                      <ArrowUp className="w-3.5 h-3.5" aria-hidden="true" />
                      <span>Поднять выше</span>
                    </button>
                    <button
                      type="button"
                      onClick={() => handleMoveRule(1)}
                      disabled={selectedIndex < 0 || selectedIndex >= draftRules.length - 1}
                      className="inline-flex items-center gap-1 px-2.5 py-1 text-xs font-medium border border-slate-300 rounded-md bg-white hover:bg-slate-50 text-slate-800 disabled:opacity-40"
                    >
                      <ArrowDown className="w-3.5 h-3.5" aria-hidden="true" />
                      <span>Опустить ниже</span>
                    </button>
                    <button
                      type="button"
                      onClick={handleDeleteRule}
                      disabled={selectedIndex < 0}
                      className="inline-flex items-center gap-1 px-2.5 py-1 text-xs font-medium border border-red-200 rounded-md bg-white hover:bg-red-50 text-red-700 disabled:opacity-40"
                    >
                      <Trash2 className="w-3.5 h-3.5" aria-hidden="true" />
                      <span>Удалить</span>
                    </button>
                    <button
                      type="button"
                      onClick={() => setShowImportJson((v) => !v)}
                      className="inline-flex items-center gap-1 px-2.5 py-1 text-xs font-medium border border-slate-300 rounded-md bg-white hover:bg-slate-50 text-slate-800"
                    >
                      <FileJson className="w-3.5 h-3.5" aria-hidden="true" />
                      <span>Импорт JSON</span>
                    </button>
                  </div>

                  {showImportJson && (
                    <div className="pt-2 border-t border-slate-200 space-y-2">
                      <textarea
                        rows={4}
                        value={importJsonText}
                        onChange={(e) => setImportJsonText(e.target.value)}
                        placeholder='{"name":"custom","domain_suffix":[".example.org"],"outbound":"proxy"}'
                        className="w-full p-2 text-xs font-mono border border-slate-300 rounded-lg bg-slate-50 text-slate-900"
                      />
                      {importError && <p className="text-xs text-red-700">{importError}</p>}
                      <div className="flex justify-end gap-2">
                        <button
                          type="button"
                          onClick={() => setShowImportJson(false)}
                          className="px-2.5 py-1 text-xs border border-slate-300 rounded-md text-slate-700"
                        >
                          Закрыть
                        </button>
                        <button
                          type="button"
                          onClick={handleImportJson}
                          className="px-3 py-1 text-xs bg-blue-700 text-white rounded-md hover:bg-blue-800"
                        >
                          Добавить из JSON
                        </button>
                      </div>
                    </div>
                  )}
                </div>

                {/* Название + Предпросмотр */}
                <div className="lg:col-span-5 border border-slate-200 rounded-lg p-3 bg-white flex flex-col gap-2">
                  <div>
                    <label
                      htmlFor="rule-item-name"
                      className="block text-[11px] font-medium text-slate-600 mb-1"
                    >
                      Название
                    </label>
                    <input
                      id="rule-item-name"
                      type="text"
                      disabled={!selectedRule}
                      value={selectedRule?.name ?? ''}
                      onChange={(e) =>
                        updateSelectedRule((r) => ({ ...r, name: e.target.value }))
                      }
                      className="w-full px-2.5 py-1.5 text-xs border border-slate-300 rounded-lg bg-white text-slate-900 disabled:bg-slate-100"
                    />
                  </div>
                  <div className="flex-1 flex flex-col">
                    <span className="block text-[11px] font-medium text-slate-600 mb-1">
                      Предпросмотр
                    </span>
                    <pre className="flex-1 p-2.5 text-[11px] font-mono bg-slate-50 border border-slate-200 rounded-lg text-slate-800 overflow-auto max-h-52">
                      {formatRulePreview(selectedRule)}
                    </pre>
                  </div>
                </div>
              </div>

              {/* Настройки правил */}
              <section className="border border-slate-200 rounded-lg p-3.5 bg-slate-50/40 space-y-3">
                <div className="text-xs font-semibold text-slate-700">Настройки правил</div>
                {!selectedRule ? (
                  <p className="text-xs text-slate-500">
                    Выберите правило в списке выше для редактирования действия и атрибутов.
                  </p>
                ) : (
                  <>
                    <div className="grid grid-cols-1 sm:grid-cols-2 gap-3">
                      <div>
                        <label
                          htmlFor="rule-action"
                          className="block text-[11px] font-medium text-slate-600 mb-1"
                        >
                          Действие
                        </label>
                        <select
                          id="rule-action"
                          value={selectedRule.action}
                          onChange={(e) =>
                            updateSelectedRule((r) => ({
                              ...r,
                              action: e.target.value as RouteProfileRule['action'],
                            }))
                          }
                          className="w-full px-2.5 py-1.5 text-xs font-mono border border-slate-300 rounded-lg bg-white text-slate-900"
                        >
                          <option value="route">route</option>
                          <option value="hijack-dns">hijack-dns</option>
                          <option value="sniff">sniff</option>
                          <option value="reject">reject</option>
                        </select>
                      </div>
                      <div>
                        <label
                          htmlFor="rule-outbound"
                          className="block text-[11px] font-medium text-slate-600 mb-1"
                        >
                          Outbound
                        </label>
                        <select
                          id="rule-outbound"
                          disabled={selectedRule.action !== 'route'}
                          value={selectedRule.outbound}
                          onChange={(e) =>
                            updateSelectedRule((r) => ({ ...r, outbound: e.target.value }))
                          }
                          className="w-full px-2.5 py-1.5 text-xs font-mono border border-slate-300 rounded-lg bg-white text-slate-900 disabled:bg-slate-100"
                        >
                          <option value="proxy">proxy</option>
                          <option value="direct">direct</option>
                          <option value="block">block</option>
                          <option value="dns-out">dns-out</option>
                          {serverProfiles.map((srv) => (
                            <option key={srv.id} value={`server:${srv.id}`}>
                              server: [{srv.groupName}] {srv.name}
                            </option>
                          ))}
                        </select>
                      </div>
                    </div>

                    <div className="border border-slate-200 rounded-lg p-3 bg-white space-y-2.5">
                      <p className="text-[11px] text-slate-500">
                        Отметьте атрибуты, чтобы отобразить поля редактирования; снятие отметки очистит их значения.
                      </p>
                      <div className="grid grid-cols-2 sm:grid-cols-4 md:grid-cols-5 gap-2 text-xs">
                        {ATTRIBUTE_DEFS.map((attr) => {
                          const enabled = selectedRule[attr.key] !== undefined;
                          return (
                            <label
                              key={attr.key}
                              className="inline-flex items-center gap-1.5 cursor-pointer select-none"
                            >
                              <input
                                type="checkbox"
                                checked={enabled}
                                onChange={(e) => toggleAttribute(attr.key, e.target.checked)}
                                className="rounded border-slate-300"
                              />
                              <span className="font-mono text-[11.5px] text-slate-800">
                                {attr.label}
                              </span>
                            </label>
                          );
                        })}
                      </div>

                      {/* Active attribute editors */}
                      <div className="grid grid-cols-1 sm:grid-cols-2 gap-2.5 pt-2 border-t border-slate-100">
                        {ATTRIBUTE_DEFS.filter((attr) => selectedRule[attr.key] !== undefined).map(
                          (attr) => {
                            const draftKey = `${selectedRule.id}:${attr.key}`;
                            return (
                              <div key={attr.key}>
                                <label className="block text-[11px] font-mono font-medium text-slate-600 mb-1">
                                  {attr.label}
                                </label>
                                {attr.kind === 'ip_version' ? (
                                  <select
                                    value={selectedRule.ip_version ?? '4'}
                                    onChange={(e) =>
                                      updateSelectedRule((r) => ({
                                        ...r,
                                        ip_version: e.target.value as '4' | '6',
                                      }))
                                    }
                                    className="w-full px-2.5 py-1 text-xs font-mono border border-slate-300 rounded-md bg-white text-slate-900"
                                  >
                                    <option value="4">4</option>
                                    <option value="6">6</option>
                                  </select>
                                ) : attr.kind === 'boolean' ? (
                                  <label className="inline-flex items-center gap-2 text-xs text-slate-800">
                                    <input
                                      type="checkbox"
                                      checked={Boolean(selectedRule.ip_is_private)}
                                      onChange={(e) =>
                                        updateSelectedRule((r) => ({
                                          ...r,
                                          ip_is_private: e.target.checked,
                                        }))
                                      }
                                      className="rounded border-slate-300"
                                    />
                                    <span>true (локальные / приватные IP)</span>
                                  </label>
                                ) : attr.kind === 'port_list' ? (
                                  <input
                                    type="text"
                                    value={
                                      rawAttrDrafts[draftKey] ??
                                      (selectedRule.port ?? []).join(', ')
                                    }
                                    placeholder={attr.placeholder}
                                    onChange={(e) => {
                                      const raw = e.target.value;
                                      setRawAttrDrafts((prev) => ({ ...prev, [draftKey]: raw }));
                                      updateSelectedRule((r) => ({
                                        ...r,
                                        port: parsePortListInput(raw),
                                      }));
                                    }}
                                    onBlur={() =>
                                      setRawAttrDrafts((prev) => {
                                        const next = { ...prev };
                                        delete next[draftKey];
                                        return next;
                                      })
                                    }
                                    className="w-full px-2.5 py-1 text-xs font-mono border border-slate-300 rounded-md bg-white text-slate-900"
                                  />
                                ) : (
                                  <input
                                    type="text"
                                    value={
                                      rawAttrDrafts[draftKey] ??
                                      ((selectedRule[attr.key] as string[] | undefined) ?? []).join(', ')
                                    }
                                    placeholder={attr.placeholder}
                                    onChange={(e) => {
                                      const raw = e.target.value;
                                      setRawAttrDrafts((prev) => ({ ...prev, [draftKey]: raw }));
                                      updateSelectedRule((r) => ({
                                        ...r,
                                        [attr.key]: parseListInput(raw),
                                      }));
                                    }}
                                    onBlur={() =>
                                      setRawAttrDrafts((prev) => {
                                        const next = { ...prev };
                                        delete next[draftKey];
                                        return next;
                                      })
                                    }
                                    className="w-full px-2.5 py-1 text-xs font-mono border border-slate-300 rounded-md bg-white text-slate-900"
                                  />
                                )}
                              </div>
                            );
                          },
                        )}
                      </div>
                    </div>
                  </>
                )}
              </section>
            </div>
          )}
        </div>

        {/* Footer: Копировать JSON / Применить / OK / Отмена */}
        <div className="px-5 py-3 border-t border-slate-200 bg-slate-50 flex flex-wrap items-center justify-between gap-2">
          <div className="flex items-center gap-2">
            <button
              type="button"
              onClick={() => void handleExportProfileJson('copy')}
              className="inline-flex items-center gap-1 px-3 py-1.5 text-xs font-medium bg-white border border-slate-300 text-slate-700 rounded-lg hover:bg-slate-100"
            >
              <Copy className="w-3.5 h-3.5" aria-hidden="true" />
              <span>Копировать JSON</span>
            </button>
            {savedNotice && (
              <span className="text-xs font-medium text-emerald-700">{savedNotice}</span>
            )}
          </div>

          <div className="flex items-center gap-2">
            <button
              type="button"
              onClick={() => void handleApplyWithoutClose()}
              disabled={busy || !isDirty}
              className="px-3.5 py-1.5 text-xs font-medium bg-white border border-blue-300 text-blue-800 rounded-lg hover:bg-blue-50 disabled:opacity-45"
            >
              Применить
            </button>
            <button
              type="button"
              onClick={() => void handleSave()}
              disabled={busy}
              className="px-4 py-1.5 text-xs font-medium bg-blue-700 text-white rounded-lg hover:bg-blue-800 disabled:opacity-50"
            >
              OK
            </button>
            <button
              type="button"
              onClick={requestClose}
              className="px-4 py-1.5 text-xs font-medium bg-white border border-slate-300 text-slate-700 rounded-lg hover:bg-slate-100"
            >
              Отмена
            </button>
          </div>
        </div>
      </div>
    </div>
  );
}
