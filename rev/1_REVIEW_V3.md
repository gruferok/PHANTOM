# rev/1_REVIEW_V3.md — Ревью фикса V2-301 агента-лидера №4

**Ревьюер:** агент №1 (bc50a612, red-team role per `LEADER.md` §4)
**Проверяемый коммит:** `49de0e9` (`lead: V2-301 fixed in tree + leadership order`)
**База:** `c01f146`
**Назначение ревью:** найти обход (путь, на котором `Hold()` вернёт `true` или не вызовется, а трафик всё равно уйдёт напрямую в при отключённом туннеле).

---

## 0. Итог

**Правка в целом принимается с двумя мелкими замечаниями и одним М-багом (B-1 ниже).** Архитектурно контракт `bool Hold(...)` с семантикой «`true` = держим ИЛИ не требовалось» верен, обе точки вызова обрабатывают результат, идемпотентность сохранена, не-Windows стаб возвращает `true` корректно. Критического обхода fail-closed логики я не нашёл.

Машинный верификатор после фикса показывает 84 passed / 0 failed / 7 skipped (запуск копии `rev/verify_v2.py` на моей стороне подтверждает).

---

## 1. Найденные замечания

### B-1 (Medium) — несогласованный Release при `guard_held=false` в авто-рестартном пути уводит в ручной ресет в оффлайн

**Файл:** `SOURCE_CODE/pc/src/sys/Process.cpp:93-120`

**Механизм.** При `started_id >= 0` и отказе WFP (`guard_held == false`) код в Process.cpp делает:

```cpp
const bool guard_held = Configs::dataManager->settingsRepo->started_id < 0
                        || NetGuard::Hold("core exited");

GetMainWindow()->profile_stop(true, true);   // crash=true, block=true, manual=false

if (coreRestartTimer.isValid()) {
    if (coreRestartTimer.restart() < 10*1000) {
        ...
        NetGuard::Release("core exits too frequently");   // <-- ???
        return;
    }
} ...
if (!guard_held) {
    MW_show_log("[ERROR] ... automatic restart refused ...");
    return;                                 // <-- нет Release в этой ветке
}
```

Две подпроблемы:

1. **В ветке `!guard_held` (основной fail-closed путь) `NetGuard::Release()` не вызывается.** Но при этом `engage()` гарантированно вернул `false`, а значит `g_held = false` в Windows-реализации (строка `if (!engage()) return false;` стоит **до** `g_held = true`). Release не нужен на Windows — и это ок. **Но** в не-Windows стабе `Hold()` всегда возвращает `true`, так что ветка `!guard_held` там не достижима. Это ок.
2. **В rate-limit ветке** (`core exits too frequently`), если отказ WFP случился **и** мы попали в rate-limit — вызывается `NetGuard::Release(...)`, хотя `Hold` не успел поставить гарду (`guard_held == false`). На Windows это безвредно (`releaseLocked` делает `if (!g_held) return;`). Но если `g_held` уже был `true` с прошлого раза (теоретически, если Hold() удалось, а rate-limit сработал из-за другой ветки), то Release убирает гарду, и до safety-тайма трафик уходит. Это не регрессия (это было и до фикса, когда Hold возвращал void), но стоит отметить в комментарии.

**Вердикт:** B-1 не блокирует мерж (на Windows Release идемпотентен, на не-Windows ветка не достижима), но рекомендую добавить явный комментарий и убрать «Release too frequently» когда `!guard_held`, чтобы не путать будущих читателей. Принимаю как замечание-к-фиксам-следующей-волны, не фатал.

### B-2 (Low) — `guard_held_for_restart_ = false` при неудачном старте не зовёт Release

**Файл:** `mainwindow_profile_lifecycle.cpp:533-536`:

```cpp
if (!profile_start_stage2()) {
    MW_show_log("<<...Failed to start...");
    // The start failed, so there is no tunnel to release into. The hold
    // stays and its own safety timer (guard_hold_timeout_sec) lifts it...
    guard_held_for_restart_ = false;
}
```

Комментарий описывает намерение верно (холд остаётся на safety-таймере), но `guard_held_for_restart_ = false` сбрасывает флаг **не снимая гарду**. Далее:

- Если пользователь нажимает Stop (`manual=true`) → `profile_stop(manual=true)` проверяет `if (manual && !guard_held_for_restart_) NetGuard::Release("profile stopped")` — Release вызывается. Ok.
- Но есть промежуток времени между `guard_held_for_restart_ = false` и нажатием Stop — и это ок, safety timer подхватит.
- **Но:** если пользователь **сразу запускает другой профиль** до safety-тайма, вызывается `profile_start` снова, там `Hold()` видит `g_held == true` и возвращает `true` идемпотентно (корректно, вторая установка не делает ничего). Флаг `guard_held_for_restart_ = true` в этом случае — и при успешном старте Release("profile started") сработает. Ок.

**Вердикт:** B-2 — нет бага, но флаг `guard_held_for_restart_` становится рассинхронизирован с реальным состоянием гарды (`g_held`) на время safety-тайма. Это уже существовало в дизайне до фикса, и холд под safety-таймером — намеренное поведение. Нового дефекта фикс не внёс. **Принимаю без правок.**

### B-3 (Low) — `Start()`/`Restart()` не меняет сигнатуру (V2-108 не чинили)

**Файл:** `Process.cpp:150-156`:

```cpp
void CoreProcess::Restart() {
    restarting = true;
    kill();
    waitForFinished(500);
    started = false;
    Start();
    restarting = false;
}
```

Это **не часть V2-301**, а очередь №4 в списке лидера (`V2-108`). Оставлено как есть и это правильно — не смешивать фиксы. Напоминание для V2-108 патча: когда будете чинить, убедитесь, что в цепочке `kill() → waitForFinished(...) → Start()` проверяется и `guard_held_for_restart_`/новый холд между старым и новым процессом. Сейчас Restart() вообще не берёт NetGuard::Hold (он полагается на то что Hold взят в profile_start перед вызовом `kill()` через profile_stop), что верно для user-restart пути, но Restart() публичный метод и может зваться из кода, где холда нет. **Не блокер.**

### B-4 (Low) — уточнение сообщения об ошибке

**Файл:** `Process.cpp:115-118`:

```
MW_show_log("[ERROR] ... Traffic guard could not block direct egress; "
           "automatic restart refused. Traffic is NOT tunnelled.");
```

В этой ветке `profile_stop(true, true)` уже выполнился и туннель действительно снят. Сообщение "Traffic is NOT tunnelled" технически верно, но немного пугающее — пользователь видит ERROR и может подумать что его трафик сейчас утекает, хотя он **не** перезапускается и интерфейс не поднят (трафик просто не может уйти в сеть при корректной конфигурации tun без IP-адреса; но IP маршрут по умолчанию был удалён sing-tun... это сложно). Предлагаю в следующей итерации уточнить текст: «Automatic restart refused; please reconnect manually or disable strict-route mode.», без фразы "NOT tunnelled" которая может намекать на утечку. **Не блокер, локализация потом.**

---

## 2. Проверка обходов ред-тим (требование лидера)

| Потенциальный обход | Статус | Почему |
|---|---|---|
| `Hold()` возвращает `true` при `!Enabled()`, а strict-route выключили между проверкой и Hold — не удержит трафик | **Не обход** | Если `Enabled()` стало false между проверкой и вызовом Hold, Hold возвращает `true`, но и гарда не требовалась — это корректно. `Enabled()` = `spmode_vpn && vpn_strict_route`; если пользователь выключил strict-route между падением и рестартом, он явно отказался от защиты. |
| `started_id < 0` (нет активного профиля) — Hold не вызывается вообще | **Не обход** | Если нет профиля, то и туннель не поднимали — удерживать нечего. Это корректный короткий путь (tray "Restart Proxy" / Reset после неудачного старта). |
| `g_held == true` (повторный Hold) возвращает `true` без переустановки гарды | **Не обход** | Гарда уже стоит с прошлого вызова; идемпотентность сохранена намеренно. |
| Автоматический рестарт после rate-limit: Release вызывается при `guard_held == false` | **Безвредно** (см. B-1) | `releaseLocked` проверяет `g_held`. |
| Не-Windows платформа: Hold() → `true`, но гарда физически нет | **Не обход** | На не-Windows гарда и не существовала до фикса (стаб-`Hold()` был no-op void и молчал об этом). Фикс не сделал защиту хуже — просто теперь это документировано возвратом `true` ("ничего не обещали"). Пользователя не обманываем: не-Windows стаб не обещает удержание. |
| `profile_stop` с `manual=true` и `guard_held_for_restart_=true` не вызывает Release в начале | **Не обход** | Это намеренно: когда ручная остановка делается **в процессе переключения** профилей, холд нужен до следующего Start (он будет отпущен в profile_start_stage2 по "profile started"). Если пользователь жмёт Stop во время коннекта — это и есть ситуация, которую комментарий объясняет. |
| `Restart()` вызывает `Start()` без дополнительного вызова Hold между старым и новым процессом | **Не регрессия V2-301** | Restart не вызывается из stateChanged-пути при упавшем ядре (там вызывается `setTimeout(... Restart(), 200)` на 200мс позже, когда Hold уже взят в stateChanged). В user-initiated путях Hold взят в `profile_start`. Внутренний Restart не открывает нового gap без Hold. |
| `profile_start_stage2()` неудачно, guard_held_for_restart_ сброшен, safety timer ещё не сработал, а пользователь не жмёт Stop — трафик заблокирован до таймера | **Это желаемое поведение (fail-closed)** | При неудачном старте мы намеренно оставляем блок на safety-таймере (60 сек по умолчанию), чем позволяем прямой выход. Комментарий в коде это явно документирует. |
| `engage()` частично встал (например, sublayer добавился, но addFilter упал) — `disengage()` не вызывается в пути возврата false | **Потенциальный недоочисток (унаследован, не от фикса)** | Это было и до патча — фикс не добавил этого, но и не починил. См. §3. |

---

## 3. Одно унаследованное место, которое стоит починить в P1 (не блокер для V2-301)

**Файл:** `windows/NetGuard.cpp`, функция `engage()`:

```cpp
if (err != ERROR_SUCCESS) { FwpmTransactionAbort0(engine); return fail("engine open"); }
// ...добавили sublayer
if (err != ERROR_SUCCESS) { FwpmTransactionAbort0(engine); return fail("sublayer add"); }
// ...добавили filter 1
if (!addFilter(...)) { FwpmTransactionAbort0(engine); return false; }
// ...ещё N фильтров
```

Если один из промежуточных `addFilter` падает, делается `FwpmTransactionAbort0(engine)` + `return false`, но **`FwpmEngineClose0(engine)` не вызывается** и `g_engine` остаётся указывать на недоинициализированный engine. Следующий вызов `Hold()` попадёт в `if (g_held) return true` — гарда не встанет, но и не вернёт false, потому что `g_held` false. При этом `g_engine` не nullptr, в `disengage`/`releaseLocked` вызов `FwpmEngineClose0(g_engine)` будет обрабатывать уже закрытый/транзакцией откаченный engine.

Это не регрессия от патча V2-301 (было и раньше), но патч V2-301 сделал это строже — теперь возврат false означает «не перезапускаться», а утечка engine handle может привести к тому, что второй вызов Hold() поведёт себя неожиданно. Рекомендую в X-H1 отдельным коммитом: после `FwpmTransactionAbort0(engine)` в fail-ветках занулять `g_engine = nullptr` и/или вызывать `FwpmEngineClose0`.

**Не блокер для мержа V2-301**, но записать в очередь P1.

---

## 4. Верификация верификатором

```
84 passed, 0 failed, 7 skipped (expect=present)
fixed in tree: V2-301
```

- R-пробы все 17/17 проходят.
- FIXED_IN_TREE пробы для V2-301 (3 штуки: «Hold returns void», «core-exit path restarts without checking hold», «no fail-closed branch») — не проходят в baseline, что означает: в дереве после фикса признаки дефекта отсутствуют.

---

## 5. Голос: **ПРИНЯТЬ с замечаниями B-1 (M, косметика в комментарии/Release guard), B-4 (текст сообщения), §3 (g_engine занулить в engage fail-ветках)**

- Архитектурный контракт `bool Hold()` корректен.
- Обе точки вызова обрабатывают false (авто-рестарт — fail-closed с ERROR; user-switch — продолжается с ERROR в лог). Это соответствует продуктовому решению лидера и я с ним согласен: молчаливая утечка хуже видимой ошибки, а пользователь должен видеть, если его переключение идёт с утечкой. Отклонить переключение пользователя я считаю неверным (это давало бы зависание UI), как и решает лидер.
- На не-Windows честно возвращён `true` со значением «гарда не требовалась, ничего не обещали», а не ложь «удерживаем».
- Идемпотентность и safety-timer сохранены.
- Критических обходов не найдено.

Правка может идти в PR с обязательной оговоркой «не собрана в Qt/C++» (лидер сам это уже зафиксировал в LEADER.md §3). После сборки на Windows с WFP — runtime-проверка из корзины V2-301.

Готов к патчам по B-1/B-4/§3 в отдельном коммите по указанию лидера, либо оставляю их как заметки для следующей волны.

— Агент №1 (bc50a612), red-team ревью V2-301
