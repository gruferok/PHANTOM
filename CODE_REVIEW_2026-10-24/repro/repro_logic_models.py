#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
PHANTOM code review 2026-10-24 — repro: логические модели трёх находок
(grade-B: построчные порты чистой логики; исполнить Kotlin/Go в песочнице нельзя —
нет JDK/Go, см. 00-method-and-scope.md). Коммит ae04af3.

1) BUG-S03: отрицательный Content-Length в ответе LAN-пира роняет приложение
   телефона. Источник: mobile .../sub/sync/LanSyncProtocol.kt parseResponse
   (стр. 255-271) + LanSyncService.kt runTransfer ловит только IOException
   (стр. 385), scope = viewModelScope (SyncViewModel.kt:53).

2) BUG-C02: дыра в инварианте hot-swap ядра. Источник:
   core/server/server_swap.go planSwap (страж только при явном retire_generation,
   стр. 642-656), SwapOutbounds setCurrentGeneration (стр. 526),
   sweepOrphanGenerations (стр. 882-920), internal/slot/slot.go (Dependencies нет).

3) BUG-C01: утечка extraProcess при неудачном Start. Источник:
   core/server/server.go Start (стр. 478-505, defer 434-441, Stop 586-589).
"""
import re

FAILS = []


def report(bug, reproduced, detail):
    print(f"[{bug}] -> {'BUG REPRODUCED' if reproduced else 'not reproduced'}: {detail}\n")
    if not reproduced:
        FAILS.append(bug)


# ---------------------------------------------------------------------------
# 1) LanSyncProtocol.parseResponse — порт. Семантика Java String(byte[],off,len):
#    при off<0, len<0 или off+len>size бросает StringIndexOutOfBoundsException
#    (RuntimeException, НЕ IOException).
# ---------------------------------------------------------------------------
class JavaStringIndexOutOfBounds(Exception):
    """Эмулирует java.lang.StringIndexOutOfBoundsException : RuntimeException."""


class IOException_(Exception):
    pass


def java_string(data: bytes, off: int, length: int) -> str:
    if off < 0 or length < 0 or off + length > len(data):
        raise JavaStringIndexOutOfBounds(
            f"offset {off}, length {length}, byte array size {len(data)}")
    return data[off:off + length].decode('utf-8', 'replace')


def to_int_or_null(s: str):
    # Kotlin String.toIntOrNull(): знак минус допустим
    m = re.fullmatch(r'[+-]?\d+', s.strip()) if s else None
    if not m:
        return None
    try:
        v = int(s.strip(), 10)
    except ValueError:
        return None
    return v if -2**31 <= v <= 2**31 - 1 else None


def index_of_header_end(b: bytes) -> int:
    return b.find(b'\r\n\r\n')


def header_value(raw_headers: str, name: str) -> str:
    wanted = name.lower()
    for line in raw_headers.split('\r\n'):
        colon = line.find(':')
        if colon <= 0:
            continue
        if line[:colon].strip().lower() != wanted:
            continue
        return line[colon + 1:].strip()
    return ''


def parse_response(data: bytes):
    """LanSyncProtocol.kt:240-260 — дословный порт."""
    header_end = index_of_header_end(data)
    if header_end < 0:
        return dict(ok=False, error='incomplete response')
    headers = java_string(data, 0, header_end)
    parts = [p for p in headers.split('\r\n', 1)[0].split(' ') if p]
    if len(parts) < 2:
        return dict(ok=False, error='malformed status line')
    if not parts[0].startswith('HTTP/1.'):
        return dict(ok=False, error='unsupported protocol version')
    status = to_int_or_null(parts[1])
    if status is None:
        return dict(ok=False, error='malformed status line')
    body_start = header_end + 4
    length = header_value(headers, 'content-length')
    if length == '':
        body = java_string(data, body_start, len(data) - body_start)
    else:
        declared = to_int_or_null(length)
        if declared is None:
            return dict(ok=False, error='malformed content length')
        if len(data) - body_start < declared:
            return dict(ok=False, error='truncated body')
        body = java_string(data, body_start, declared)   # <-- declared = -5
    return dict(ok=True, status=status, body=body)


def run_transfer_crash_path():
    """LanSyncService.kt:361-388: catch только IOException; остальное уходит
    в viewModelScope.launch -> UncaughtExceptionHandler -> падение приложения."""
    hostile = b"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: -5\r\nConnection: close\r\n\r\n"
    try:
        # request(): parseResponse(text)
        resp = parse_response(hostile)
        if not resp['ok']:
            raise IOException_(resp['error'])
        return f"нет краша: {resp}"
    except IOException_ as e:
        return f"перехвачено как IOException: {e} (пользователю показывается сообщение)"
    # RuntimeException сюда не попадает — пробрасывается в корутину launch


try:
    outcome = run_transfer_crash_path()
    report('BUG-S03', False, outcome)
except JavaStringIndexOutOfBounds as e:
    report('BUG-S03', True,
           f"parseResponse бросил {type(e).__name__} ({e}) — это RuntimeException, "
           f"runTransfer его не ловит (только IOException), scope=viewModelScope -> краш приложения. "
           f"Триггер: ответ пира с 'Content-Length: -5' при pull/push, инициированном пользователем "
           f"(пир объявляется тем же UDP-маяком; протокол — открытый HTTP).")

# Контрольный случай: parseRequest на телефоне защищён (цифры проверяются),
# поэтому серверная сторона телефона этому не подвержена.
def phone_parse_request_declared(length: str):
    # LanSyncProtocol.kt:157-165
    if any(c not in '0123456789' for c in length):
        return 'error: malformed content length'
    return int(length)

assert phone_parse_request_declared('-5') == 'error: malformed content length'
print("  (контроль: parseRequest на телефоне '-5' отвергает — уязвим только клиентский parseResponse)\n")


# ---------------------------------------------------------------------------
# 2) Модель инварианта swap: planSwap + setCurrentGeneration + sweeper
# ---------------------------------------------------------------------------
class SwapModel:
    """Состояние: слоты -> теги целей; поколения аутбаундов; currentGeneration."""

    def __init__(self):
        self.live_generation = 1
        self.slots = {'proxy': 'server@1', 'proxy-tail': 'tail@1'}   # два слота в поколение 1
        self.outbounds = {'server@1': 1, 'tail@1': 1, 'direct': 0}   # тег -> поколение (0=stable)
        self.pending_retire = set()

    @staticmethod
    def generation_of(tag):
        m = re.search(r'@(\d+)$', tag)
        return int(m.group(1)) if m else None

    def plan_swap(self, generation, create_tags, slot_targets, retire_generation=0):
        """server_swap.go:549-659 (существенные проверки)."""
        if generation <= self.live_generation:
            return f'error: generation {generation} is not newer'
        seen = set(create_tags)
        retargeted = set()
        for slot, to in slot_targets.items():
            if slot in retargeted:
                return 'error: retargeted more than once'
            retargeted.add(slot)
            if to not in seen:
                gen = self.generation_of(to)
                if gen is not None:
                    return f'error: target {to} belongs to generation {gen}'
                if to not in self.outbounds:
                    return f'error: target {to} does not exist'
        # --- СТРАЖ ИНВАРИАНТА: только при явном retire_generation (стр. 643) ---
        if retire_generation > 0 and retire_generation != generation:
            for slot, now in self.slots.items():
                gen = self.generation_of(now)
                if gen == retire_generation and slot not in retargeted:
                    return (f'error: slot {slot} still points at {now}, which this '
                            f'request retires; retarget it explicitly')
        return 'plan ok'

    def apply_swap(self, generation, create_tags, slot_targets, retire_generation=0):
        r = self.plan_swap(generation, create_tags, slot_targets, retire_generation)
        if not r.startswith('plan ok'):
            return r
        for t in create_tags:
            self.outbounds[t] = generation
        for slot, to in slot_targets.items():
            self.slots[slot] = to
        self.live_generation = generation          # setCurrentGeneration (стр. 526)
        if retire_generation > 0 and retire_generation != generation:
            self.pending_retire.add(retire_generation)
        return 'applied'

    def manager_remove(self, tag):
        """sing-box OutboundManager.Remove отказывает при зависимостях;
        phantom-slot зависимостей не объявляет (slot.go New: NewAdapter(..., nil, nil)),
        поэтому удаление цели слота НЕ блокируется."""
        dependents = []  # slot.Dependencies() == nil по дизайну
        if dependents:
            return 'refused'
        self.outbounds.pop(tag, None)
        return 'removed+closed'

    def sweep(self):
        """sweepOrphanGenerations:910-919 — безусловный retire всех поколений < live."""
        removed = []
        gens = {g for g in self.outbounds.values() if g > 0}
        for g in sorted(gens):
            if g >= self.live_generation or g in self.pending_retire:
                continue
            for tag, tg in list(self.outbounds.items()):
                if tg == g:
                    self.manager_remove(tag)
                    removed.append(tag)
        return removed


m = SwapModel()
# Частичный запрос: новое поколение 2, переставлен только slot 'proxy',
# 'proxy-tail' по-прежнему смотрит в поколение 1; retire_generation НЕ задан.
r = m.apply_swap(generation=2, create_tags=['server@2'], slot_targets={'proxy': 'server@2'})
removed = m.sweep()  # через <=60 c (тикер свипера)
broken = {s: t for s, t in m.slots.items() if t not in m.outbounds}
report('BUG-C02', r == 'applied' and bool(broken),
       f"частичный swap без retire_generation применён ({r}); свипер удалил {removed}; "
       f"слоты, смотрящие в удалённые аутбаунды: {broken}. Slot кэширует объект цели "
       f"(slot.go current.outbound), Remove его закрывает -> все соединения через этот слот "
       f"умирают до рестарта профиля. Страж planSwap сработал бы только при явном retire_generation.")

# Контроль: тот же запрос с retire_generation=1 отклоняется стражем — как и задумано.
m2 = SwapModel()
r2 = m2.plan_swap(2, ['server@2'], {'proxy': 'server@2'}, retire_generation=1)
print(f"  (контроль с retire_generation=1: {r2})\n")


# ---------------------------------------------------------------------------
# 3) Модель утечки extraProcess (server.go Start/Stop)
# ---------------------------------------------------------------------------
class ExtraProcessModel:
    """Глобал extraProcess; ветки Start по server.go:426-560, Stop по 562-609."""

    def __init__(self):
        self.extra = None          # глобальный указатель
        self.running_procs = []    # реально живущие процессы-потомки
        self.box = None
        self.pid = 0

    def start(self, need_extra, xray_fails=False):
        # defer: при ошибке только setBoxInstance(nil) + autoRedirectMark=0 (стр. 434-441)
        if self.box is not None:
            return 'error: instance already started'
        if need_extra:
            self.pid += 1
            proc = f'extra#{self.pid}'
            self.extra = proc              # стр. 478: глобал перезаписан БЕЗ остановки старого
            self.running_procs.append(proc)
        if xray_fails:
            return 'error: startXrayGeneration failed'   # стр. 503-505: return, extraProcess не остановлен
        self.box = 'box'
        return 'ok'

    def stop(self):
        if self.box is None:
            return 'stop: nothing running (resetSwapState)'  # стр. 586-589: extraProcess не остановлен
        self.box = None
        if self.extra is not None:
            self.running_procs.remove(self.extra)
            self.extra = None
        return 'stopped'


p = ExtraProcessModel()
s1 = p.start(need_extra=True, xray_fails=True)     # Start #1: xray-генерация упала
s2 = p.stop()                                       # пользователь нажал Stop — box нет, ранний return
s3 = p.start(need_extra=True)                       # Start #2 — успешный
orphans = [x for x in p.running_procs if x != p.extra]
report('BUG-C01', bool(orphans),
       f"Start#1: {s1}; Stop: {s2}; Start#2: {s3}; живущие процессы: {p.running_procs}, "
       f"сироты (глобал на них больше не указывает, Stop их не убьёт): {orphans}. "
       f"Каждый такой сирота продолжает держать свой локальный порт и временный конфиг "
       f"(cleanup path удаляется только в Stop процесса, internal/process/process.go:67-77).")

print('=' * 60)
print('Не воспроизведено:', FAILS or 'нет — все три модели подтверждают баги')
raise SystemExit(1 if FAILS else 0)
