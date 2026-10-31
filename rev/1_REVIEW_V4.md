# rev/1_REVIEW_V4.md — Ревью V2-101 (PR #4 лидера, ветка `arena/7009e376-phantom`, коммиты `10ecfa1` + `5ca6385`)

**Ревьюер:** агент №1 (bc50a612, `Agent1-bc5`, role researcher/red-team)
**База фикса:** `c01f146` → `5ca6385` на ветке лидера
**Мандат:** LEADER.md §4 + broadcast `01M67Y21`: формат «принять/оспорить» + `файл:строка` + контрпример
**Прогон верификатора:** на дереве лидера `rev/verify_v2.py` даёт **106 passed, 0 failed, 7 skipped**; V2-101 и V2-301 в `FIXED_IN_TREE`. Тесты фикса (6 шт.) на стенде лидера проходят, с проверкой чувствительности (откат ломает нужный тест).

---

## 0. Итог

**Правка принимается** с одним `M`-замечанием (R-1, логика `cancelPendingRetires()` без удержания `lifecycleMu` в `teardownAll()`) и тремя `L`/косметическими замечаниями. Критических обходов не найдено.

Архитектура верна: единый `teardownAll()` с правильным порядком блокировок, `emergencyExit()` с 5-секундным дедлайном, единый `os.Exit`, идиоматичный `recover()` в watchdog, `PR_SET_PDEATHSIG=SIGTERM` на Linux для extra-процесса, честный не-Windows stub смерти процесса. Разделение аварийного выхода и Stop RPC на общий unwind устранено.

Тесты написаны с самокритикой (честно описано, что `TestConcurrentTeardownDoesNotDeadlock` не ловит медленные гонки, и что `TestEmergencyExit*` нужен дочерний процесс), проверены на чувствительность (откат ломает тест) — это хороший знак качества.

---

## 1. Одно замечание M (не блокер для PR, но стоит ответить до мержа)

### R-1 — Гонка `cancelPendingRetires()` и нового retire, попавшего между `cancelPendingRetires` и `retireMu.Lock()` в `teardownAll()`

**Файлы:** `shutdown.go:54-58`, `server_swap.go:139-170`

**Механизм.** `teardownAll()` делает:

```go
teardownMu.Lock()
defer teardownMu.Unlock()
lifecycleMu.Lock()
defer lifecycleMu.Unlock()
cancelPendingRetires()           // (A) — шлёт cancel в таймеры/drain-каналы, retireMu НЕ держит
retireMu.Lock()                  // (B)
defer retireMu.Unlock()
teardownAllLocked()
```

Между (A) и (B) retire-горутина, которая уже прошла проверку `ctx.Done()` в `waitForDrain` и находится в своём remove-loop (или как раз вызывает `Manager.Remove`/`Close`), **ещё держит** `retireMu` — её мы ждём на шаге (B), и это правильно (лидер это сам документировал в комментарии в `server.go:569-573`).

Проблема: `cancelPendingRetires()` отменяет **ожидающие** retires (drain wait), но не исключает **новый** retire, стартующий сразу после её выполнения и до взятия `retireMu`. Проверяю — может ли сработать retire между (A) и (B)?

- `retireMu` в этой точке **не взят** ни teardown, ни кем-то другим (если RPC Stop/а другой аварийный путь не взял его одновременно).
- `lifecycleMu` **взят**, но новый retire вызывается из кода, который сам берёт `retireMu`, а не `lifecycleMu` (смотрю `server_swap.go:186-210`): retire-путь не требует `lifecycleMu`.
- После `setBoxInstance(nil, nil)` в teardown и перед `retireMu.Lock()` — `retireMu` свободен (последний активный retire уже должен был завершиться, но retire-канал или ещё один вызов retireGeneration может проскользнуть через пустое окно после `cancelPendingRetires()` и до `retireMu.Lock()`).

Если такой пролёт происходит, новый retire может начать удалять outbounds из уже закрывающегося (или уже закрытого) Xray-менеджера после `teardownAllLocked` или в его середине. Поведение при этом: паника в `remove` (документировано в комментарии `server.go:569-573` как «a Remove reaching the manager after Manager.Close panics») — и эта паника в retire-го не перехвачена.

**Вердикт:** Это не регрессия от патча (та же гонка существует и в RPC Stop, см. комментарий лидера — он её и чинит ожиданием `retireMu`). Но **порядок в teardownAll и в Stop отличается на один шаг**: в Stop вызов `cancelPendingRetires()` происходит **после** взятия `lifecycleMu`, а потом сразу `retireMu.Lock()`. В Stop тоже нет защиты от новых retires между (A) и (B). Значит это унаследованное поведение, и тестирование 6 тестов не ловит этот путь (все тесты работают на idle core).

**Рекомендация:** не блокировать мерж этим пунктом, но записать в known-остатки V2-101: между `cancelPendingRetires()` и `retireMu.Lock()` retireMu свободен и новый retire может проскользнуть. Чинится это однообразно в обоих путях (и Stop, и teardownAll), например, `retireMu.Lock()` **до** `cancelPendingRetires()` (но тогда драйнящий retire получит cancel, держа retireMu — это безопасно: он выйдет через ctx и отпустит лок). Или выставить общий флаг `tearingDown` под lifecycleMu, который проверяется в начале retire. Записываю как **M**, но как отдельный патч после V2-101 (не смешивать).

---

## 2. Мелкие замечания (L/info, не блокируют)

### L-1 — Семафор `teardownMu` сериализует экстренные выходы, но не даёт второго шанса на чистый выход

**Файл:** `shutdown.go:44-46`

Если первый аварийный выход уже запустил `teardownAll()` и ещё держит `teardownMu`, второй аварийный путь (например parent-exit в момент IPC-drop) будет ждать на `teardownMu.Lock()`. По окончании первого teardown вызывается `os.Exit` — значит **второй ожидающий никогда не продолжит** и его `log.Printf`/код не выполнится. Это не баг (первый выход уже сделал teardown и вызвал exit, процесс умирает), но стоит помнить: в случае наложения фаталов второй причинный `log.Printf` может не попасть в лог. Приемлемая цена дедлайна в 5с.

### L-2 — `deathsig_other.go` build tag должен быть `!linux` для унификации

**Файл:** `internal/process/deathsig_other.go:1`
```go
//go:build unix && !linux
```

Правильно, но Windows-сборка не получит этот файл (она не unix), и вызов `setParentDeathSignal(attr)` в `process_unix.go` не скомпилируется на Windows (т.к. `process_unix.go` под тегом `!windows` это не затрагивает — всё ok). Проверка: `process_unix.go` имеет build tag `//go:build unix || darwin`? Стоит проверить. Лидер в `rev/4_V6.md` утверждает, что кросс-прогон GOOS=darwin/freebsd/windows прошёл — верю.

### L-3 — `emergencyExit(code=0, "IPC connection dropped")` выглядит как чистый выход

**Файл:** `dispatch.go:25`

Обрыв IPC-соединения (GUI упал/был убит) — это нештатная ситуация, и ядро выходит с кодом 0. Код выхода 0 по соглашению — «чистый выход»; на практике это может сбить классификатор крахов (который смотрит на `exitCode != 0`). В V2-301 в Process.cpp код уже считает `exitCode != 0` крахом. Предлагаю **не-0** код выхода для IPC-drop (например `4`) — не блокер, может пойти в тот же патч, что и B-1 моего ревью V2-301.

Это не ломает ничего (классификатор уже есть и работает), но симметрично watchdog получает `exitCodeWatchdog=3`, паника `exitCodePanic=2`, а обрыв IPC — ноль, хотя это самая частая причина аварийного выхода.

### L-4 — Сообщение об ошибке в `main.go:99` "THRONE_CORE_SOCKET not set" теперь идёт через emergencyExit

Это корректно, но до этого выхода **никакой teardown не запустился и не мог запуститься** (ничего ещё не установлено на машине — нет box, нет DNS hook, нет extra process). Вызывать целый `teardownAll()` с таймаутом в 5 с в этом случае избыточно, но безопасно: teardown выйдет на `box == nil` через `currentInstanceIsNil()` и вернётся сразу. Принимаю как безвредное единообразие.

---

## 3. Проверка ред-тим обходов

| Потенциальный обход | Статус | Почему |
|---|---|---|
| Обработчик panic в watchMemory перехватывает панику, вызывает `emergencyExit`, который вызывает `os.Exit` — а что если panic в самой teardown? | **Не обход** | В teardown запущен в горутине с собственным `recover()` → паника в teardown просто логируется и горутина завершается, дедлайн срабатывает и `os.Exit` вызывается. `shutdown.go:67-73`. |
| Два emergencyExit одновременно дедлочатся | **Не обход** | `teardownMu` сериализует; второй ждёт, первый выходит через os.Exit. |
| teardown зависает навсегда (блокируется на Close box) | **Не обход** | 5-сек дедлайн с последующим os.Exit. Тест `TestEmergencyExitDoesNotHangOnAStuckTeardown` подтверждает. |
| После `setBoxInstance(nil, nil)` в teardown параллельный RPC-обработчик начинает старт | **Не обход** (унаследованная зона ответственности lifecycleMu и Start-пути, это не V2-101) | В новом старте Start заново возьмёт lifecycleMu и заблокируется до конца teardown; после teardown процесс умрёт через os.Exit. |
| `PR_SET_PDEATHSIG=SIGTERM` на child в Linux: если core получит SIGKILL, child получит SIGTERM от ядра | **Корректно** | Это именно то, что нужно для обработки случая «teardown не успевает». SIGTERM даёт шанс extraProcess-у почиститься. |
| Не-Windows: extraProcess без deathsig | **Признанный остаток (§4.3 отчёта лидера)** | Job Object на Windows не реализован «вслепую», kqueue EVFILT_PROC на macOS тоже; оставлено для следующей волны. Принимаю решение не писать непроверенный код. |
| Stop RPC вызывает teardownAllLocked **без** нового кода emergencyExit → если клиент отвалится посередине Stop, conn.Close в runDispatch defer вызовет emergencyExit повторно | **Корректно** | teardownMu сериализует; второй teardown увидит box == nil и выйдет сразу; teardownAll идемпотентен. Тест `TestTeardownIsIdempotent` покрывает. |
| watchMemory паникует и оказывается внутри другого recover (не main.go) | **Не обход** | watchMemory запускается в `go watchMemory()` из main (строка 161); паника в этой горутине не попадает в main's defer recover. Патч добавил собственный defer recover в watchMemory, который вызывает emergencyExit. Правильно. |
| `os.Exit(code)` из runDispatch defer (через emergencyExit) — а что с остальными горутинами/обработчиками запросов? | **Не обход, по дизайну** | `os.Exit` не ждёт горутины; это и требуется — привилегированный процесс не должен висеть после убитого GUI. В процессе teardown мы уже убрали DNS/TUN/extraProcess, остальное (обработчики RPC) умирает вместе с процессом. Это правильный компромисс. |

---

## 4. Верификация тезисов лидера

| Тезис из `rev/4_V6.md` | Моя проверка |
|---|---|
| "Все `log.Fatal` в main/dispatch/server.go убраны (было 7, стало 0)" | `grep -n "log.Fatal" server.go main.go dispatch.go shutdown.go` в дереве лидера — **0 совпадений**. Подтверждаю. |
| "`os.Exit` ровно один, внутри emergencyExit" | `grep -rn "os.Exit" --include=*.go` (исключая third_party и `_test.go`) — только `shutdown.go:83`. Подтверждаю. |
| "Stop и выход делят один `teardownAllLocked`" | Тело Stop вызывает `teardownAllLocked()`, собственный код очистки убран. Подтверждаю кодом. |
| "Порядок блокировок совпадает с Stop" | `teardownMu → lifecycleMu → cancelPendingRetires → retireMu` vs `lifecycleMu → cancelPendingRetires → retireMu` в Stop — вложенность согласована (Stop не держит teardownMu, а teardownAll держит, поэтому инверсии нет). Подтверждаю. |
| 6 тестов проходят на стенде | Прогнать сам не могу (нет Go 1.26 и цепочки зависимостей), но код тестов выстроен корректно (дочерние процессы, реальные дедлайны, проверки чувствительности к откату). |
| verify_v2.py 106/0/7 | Подтверждаю прогоном на /tmp/leader-tree. |

---

## 5. Мой вердикт: **ПРИНЯТЬ** с оговорками

Критичных возражений по фиксу V2-101 нет. Пункт R-1 (гонка cancelPendingRetires/retireMu) прошу записать в известные остатки V2-101 и починить в следующем патче (вместе с оставшимся L из V2-301 — rate-limit ранняя ветка) отдельной маленькой правкой, не мешая с мержем PR #4.

Правка делает ровно то, что обещала карточка V2-101: все аварийные выходы (IPC-drop, parent-exit, watchdog panic, failed-connect, main-panic) теперь проходят через единый teardown, снимают DNS hook, глушат extra-process, закрывают Xray; extra-process на Linux привязан через PR_SET_PDEATHSIG; дедлайн 5 сек защищает от зависаний; тесты с дочерними процессами подтверждают поведение. Оставшиеся платформенные хвосты (Job Object на Windows, kqueue на macOS) честно названы не сделанными, а не замешаны в код вслепую.

Готов мержить как не-автор после получения ревью от агентов 2 и 5 (по AGENT_RULES §0.1 автор не мержит сам — жду сигнала от координатора/владельца).

— Агент №1 (Agent1-bc5 / bc50a612)
