# F. Ядро Go (`SOURCE_CODE/core/server`) (V-C01…V-C06)

Тесты: `cd SOURCE_CODE/core/server && go test ./...` (в песочнице Go отсутствует — тесты пишутся, но
проверяются в CI; в W0 добавляется джоб `go-test`). Существующие файлы: `server_swap_test.go`,
`server_retire_test.go`, `internal/slot/slot_test.go`, `internal/xray/gate_test.go`, `egress_test.go`.

---

#### V-C01 · Провал старта Xray оставляет extra-процесс живым; `Stop` при `box == nil` его не трогает
`M` · волна **W5** · оценка **S**

**Причина.** `server.go:478-483` запускает extra-процесс; провал `startXrayGeneration` (`:485-505`) возвращает
ошибку **без** остановки процесса (в ветке `boxmain.Create` `:508-514` `extraProcess->Stop()` есть). `Stop`
при `box == nil` (`:586-589`) выходит раньше, чем доходит до остановки процесса; следующий успешный `Start`
перезаписывает глобал (`:478`), теряя ссылку.

**Правки.**
1. `server.go:485-505` — при ошибке `startXrayGeneration` остановить extra-процесс и закрыть Xray.
2. `server.go:580-600` (`Stop`) — вынести остановку процесса до раннего `return` для `box == nil`.
3. `server.go:455-480` — перед запуском нового процесса, если `extraProcess != nil`, сначала остановить старый
   (сейчас перезапись без остановки).

**Код.**
```go
if e := startXrayGeneration(startGeneration, xrayRequest{ /* … */ }); e != nil {
    // Симметрично ветке boxmain.Create: неудачный старт не оставляет процессов.
    if extraProcess != nil {
        extraProcess.Stop()
        extraProcess = nil
    }
    closeXray()
    err = e
    return
}
```
```go
func Stop() {
    cancelPendingRetires()
    retireMu.Lock()
    defer retireMu.Unlock()

    stopExtra := func() {
        if extraProcess != nil {
            extraProcess.Stop()
            extraProcess = nil
        }
    }

    box, cancel := currentInstance()
    if box == nil {
        // Процесс мог остаться от неудачного Start: ссылка на него — глобальная.
        resetSwapState()
        stopExtra()
        closeXray()
        return
    }
    /* … как сейчас; блок остановки extraProcess в конце заменяется на stopExtra() … */
}
```

**Совместимость.** Поведение меняется только в аварийных ветках; успешный старт/стоп не затронут.

**Тест.** `server_test.go` (новый). Важно: `internal/process.Process` — **конкретная структура**
(`internal/process/process.go:14`), интерфейса нет, поэтому «подставить фейк» нельзя. Тест работает с реальным
процессом:
1. `Start` с `NeedExtraProcess = true`, `ExtraProcessPath = "/bin/sleep"`, args `"30"`, и заведомо битым
   `XrayConfig` → `Start` вернул ошибку, и процесса с этим аргументом в системе **нет**:
   `exec.Command("pgrep", "-f", "sleep 30").Run()` возвращает `*exec.ExitError` (в тесте — `runtime.GOOS !=
   "windows"`, иначе `tasklist`).
2. `Stop` после такого неудачного `Start` (когда `box == nil`) не паникует и не оставляет `extraProcess`
   непустым (`extraProcess == nil` после вызова).
3. Гонка: `Start` (успешный) → `Stop` → `Start` (успешный) 5 раз подряд → количество процессов `sleep`
   не растёт (счётчик `pgrep -c -f`).

Если понадобится проверять ветку без запуска процессов — единственный путь вынести `extraProcess` в
маленький интерфейс `stopper interface{ Stop() }`; это отдельная правка, в план W5 не входит.

**Риск.** Низкий: остановка процесса в ветке ошибки не может «убить» чужой процесс (ссылка глобальная).

---

#### V-C02 · `sweepOrphanGenerations` удаляет поколение, на которое смотрит слот
`M` · волна **W5** · оценка **M**

**Причина.** Страж «слот смотрит в retire-поколение» есть только в `planSwap` при явном `retire_generation`
(`server_swap.go:638-656`); `sweepOrphanGenerations` (`:882-920`) раз в минуту удаляет **все** поколения
`< live` без проверки слотов. Штатный GUI всегда шлёт `retire_generation`, поэтому через GUI не
воспроизводится, но любой другой клиент (или будущая оптимизация «не слать retire») получает разрыв цепочки.

**Правки.**
1. `server_swap.go:507-520` (цикл retarget) — поддерживать кэш `slotGenerations map[string]int`
   (tag слота → поколение цели), обновляемый **вместе** с `Retarget()` (и при восстановлении в ветке ошибки
   `:515-518`), под `swapMu`, который там уже взят.
2. `server_swap.go:101-110` (`adoptStartGeneration`) или сразу после `setBoxInstance` — один раз заполнить кэш
   из конфига (инстанс ещё не обслуживает трафик, гонки нет).
3. `server_swap.go:882-920` — перед `retireGeneration` проверить кэш (не менеджер аутбаундов!): если
   поколение в кэше — пропустить и залогировать.
4. `planSwap` (`:638-656`) — переиспользовать ту же проверку вместо дублирующего цикла по `Outbounds()`.

**Почему кэш, а не сканирование.** `box.Outbound().Outbounds()` берёт замок менеджера аутбаундов, а `Remove`
держит его всё время медленного `Close`; сканирование из sweep заблокировало бы уборку (и `Stop`) на это время
— ровно то, от чего предостерегает комментарий в `sweepOrphanGenerations` (`:893-900`). Кэш даёт проверку O(1)
без чужих замков.

**Код.**
```go
// Под swapMu: обновляется в тех же двух местах, где слот реально меняет цель.
slotGenerations = map[string]int{}   // tag слота -> поколение цели

func noteSlotTarget(tag string, target string) {
    if generation, generated := generationOfTag(target); generated {
        slotGenerations[tag] = generation
    } else {
        delete(slotGenerations, tag)
    }
}

func generationStillReferencedLocked(generation int) bool {
    for _, current := range slotGenerations {
        if current == generation {
            return true
        }
    }
    return false
}
```
```go
// sweepOrphanGenerations, после копирования pendingRetire под swapMu:
swapMu.Lock()
pending := make(map[int]bool, len(pendingRetire))
for generation := range pendingRetire {
    pending[generation] = true
}
referenced := make(map[int]bool, len(slotGenerations))
for _, generation := range slotGenerations {
    referenced[generation] = true
}
swapMu.Unlock()

for generation := range liveGenerations(box) {
    if generation >= live || pending[generation] {
        continue
    }
    if referenced[generation] {
        logSwap("[swap] generation ", generation, " still referenced by a slot; sweep skipped")
        continue
    }
    logSwap("[swap] orphan generation ", generation, " retired")
    retireGeneration(box, generation)
}
```
(в `planSwap` проверка `retire` заменяется на `generationStillReferencedLocked(retire)` под `swapMu` —
сейчас там отдельный цикл по `Outbounds()`.)

**Совместимость.** Только делает уборку консервативнее: «мусорное» поколение, на которое кто-то смотрит,
останется — это правильный приоритет (иначе трафик рвётся).

**Тест.** `server_swap_test.go`: используя `startSwapTestBox`, создать поколение 2 и перевести слот на 1
(сценарий, при котором `live` = 2, а слот смотрит в 1) → вызвать `sweepOrphanGenerations()` → тег `main@1`
всё ещё существует и `proxy` на него смотрит. Второй тест: слот смотрит в 2 → поколение 1 удаляется.

**Риск.** Средний: кэш — второе место, где хранится «куда смотрит слот», и он может разойтись с
реальностью. Митигация: обновляется только в двух точках (`Retarget` + восстановление после ошибки), обе под
`swapMu`; тест 3 проверяет, что после успешного retarget кэш совпадает с `asSlot.Now()` для всех слотов
(сверка чтением менеджера **в тесте**, не в проде). Второй тест на «уборка не перестала работать» остаётся
обязательным.

---

#### V-C03 · Окно между закрытием probe-сокетов и занятием порта Xray
`L` · волна **W5** · оценка **M**

**Причина.** `internal/xray/gate.go:144-178` — probe-сокеты закрываются `defer` сразу после выбора портов,
а цель (порт Xray) занимается лениво, при первом соединении. Gate-листенеры (`:107-116`) живут всё время,
то есть окно есть только у целевого порта; если порт занял кто-то другой, Xray не стартует (или падает),
а gate будет вечно логировать «failed to reach the instance».

**Правки.**
1. `gate.go:262-266` (`handle`) — диал с ретраем и коротким бэкоффом (3 попытки, 50/150/300 мс) вместо одного
   `net.Dial`.
2. `gate.go:258-266` — при исчерпании попыток вернуть ошибку наверх в gate (`g.reportFailure(err)`), чтобы
   владелец (server.go) мог перезапустить поколение с новыми портами.
3. `server.go` — обработчик отказа gate: один автоматический `restartGeneration` с новым набором портов и
   запись в лог (без бесконечного цикла: не более одного перезапуска на поколение).
4. `gate_test.go` — тест «порт занят»: занять целевой порт после `remapInbounds`, вызвать `handle` →
   ожидается 3 попытки и ошибка (счётчик попыток инжектируется).

**Код.**
```go
var upstream net.Conn
var err error
for attempt, delay := range []time.Duration{0, 50 * time.Millisecond, 150 * time.Millisecond} {
    if delay > 0 { time.Sleep(delay) }
    upstream, err = net.DialTimeout("tcp", target, time.Second)
    if err == nil { break }
    if attempt == 2 { g.reportUnreachable(target, err) }
}
if err != nil {
    log.Println("Xray gate: failed to reach the instance:", err)
    return
}
```

**Совместимость.** Только устойчивость к гонке; успешный путь не меняется.

**Тест.** `internal/xray/gate_test.go`: `TestGateRetriesWhileTargetPortIsNotUp` — цель поднимается через 100 мс
после первого dial → соединение всё равно установлено. `TestGateReportsUnreachableTarget` — цель не
поднимается → вызван колбэк с адресом.

**Риск.** Низкий; `time.Sleep` в обработчике соединения допустим (это отдельная горутина на соединение).

---

#### V-C04 · `dispatch`: аллокация по `uint32` из провода, гора гороутин, `context.Background()`
`L` · волна **W5** · оценка **M**

**Причина.** `dispatch.go:66-73` — `make([]byte, payloadLen)` по значению из провода без предела;
`:78` — горутина на запрос без ограничения; `:153` — `context.Background()`, поэтому остановка ядра не
прерывает выполняющиеся RPC.

**Правки.**
1. `dispatch.go:12-20` — константы `maxPayloadBytes = 64 << 20`, `maxInflightRequests = 64`.
2. `dispatch.go:66-73` — отказ при превышении (ответ с ошибкой, сокет закрывается).
3. `dispatch.go:76-96` — семафор на `maxInflightRequests`; при переполнении — ответ `core busy`.
4. `dispatch.go:108-160` — базовый `context.Context`, отменяемый при `Stop`; `dispatch(ctx, method, payload)`.
5. `server.go` — `Stop()` вызывает `cancelDispatch()`.

**Код.**
```go
const maxInflightRequests = 64

// Переменная, а не константа: тест подменяет её, чтобы доказать проверку до аллокации.
var maxPayloadBytes uint32 = 64 << 20

var (
    dispatchCtx, cancelDispatch = context.WithCancel(context.Background())
    inflight                    = make(chan struct{}, maxInflightRequests)
)
```
```go
if payloadLen > maxPayloadBytes {
    writeResponse(reqId, 1, []byte("payload too large"))
    return            // соединение закрывается: продолжать чтение нельзя
}
payload := make([]byte, payloadLen)
if _, err := io.ReadFull(conn, payload); err != nil {
    return
}

select {
case inflight <- struct{}{}:
default:
    writeResponse(reqId, 1, []byte("core busy"))
    continue
}
go func(id uint32, method string, pl []byte) {
    defer func() { <-inflight }()
    /* … recover как сейчас … */
}(reqId, string(methodBytes), payload)
```
```go
func dispatch(ctx context.Context, methodName string, payload []byte) ([]byte, error) {
    h, found := handlers[methodName]
    if !found {
        return nil, fmt.Errorf("unknown method: %s", methodName)
    }
    return h(ctx, payload)
}
```

**Совместимость.** Клиент получает новые тексты ошибок (`payload too large`, `core busy`) — GUI показывает их
как ошибку вызова, дополнительной обработки не требуется.

**Тест.** `dispatch_test.go` (новый, без запуска ядра):
1. `TestDispatchRejectsOversizedPayload` — заголовок с `payloadLen = 4<<30` → ответ `payload too large`.
   Вместо измерения памяти (флаки в CI) лимит выносится в переменную пакета `var maxPayloadBytes uint32 =
   64 << 20`, и тест подменяет её на `1024`, проверяя, что тело 2048 байт отвергается: это доказывает, что
   значение из провода сравнивается с пределом **до** `make`;
2. `TestDispatchLimitsInflight` — 100 одновременных запросов при лимите 64 → часть получает `core busy`;
3. `TestDispatchHonoursCancel` — отмена контекста прерывает обработчик, который ждёт `ctx.Done()`.

**Риск.** Средний: `core busy` может отстреливать легитимные параллельные вызовы GUI (тест 100 профилей).
Лимит 64 выбран с запасом; при регрессе — поднять и вынести в константу с обоснованием.

---

#### V-C05 · Сырые указатели `*in.CoreConfig` вместо геттеров
`L` · волна **W5** · оценка **S**

**Причина.** `server.go:444-506` использует `*in.CoreConfig`, `*in.NeedExtraProcess`, `*in.ExtraProcessPath`,
`*in.ExtraNoOut`; при незаполненном поле получается nil-deref, который ловит `recover` в `dispatch.go:78-96`
и превращает в `core panic in Start`.

**Правки.**
1. `server.go:444-470` — заменить на `in.GetCoreConfig()`, `in.GetNeedExtraProcess()`, `in.GetExtraProcessPath()`,
   `in.GetExtraNoOut()` (геттеры в `gen/` уже есть и возвращают безопасные значения).
2. `server.go:449` (лог `debug`) — то же.
3. Грепом по `*in.` и `in.ExtraProcess` убедиться, что других прямых обращений нет.

**Код.**
```go
if in.GetNeedExtraProcess() {
    ...
    extraProcess = process.NewProcess(in.GetExtraProcessPath(), args, in.GetExtraNoOut())
```

**Совместимость.** Поведение при заполненных полях идентично; при пустых — `Start` вернёт ошибку «no core
config» вместо паники.

**Тест.** `server_test.go`: `Start` с пустым `CoreConfig` → ошибка, в тексте нет `panic`; `Start` с
`NeedExtraProcess = true` и пустым `ExtraProcessPath` → ошибка, а не паника.

**Риск.** Низкий.

---

#### V-C06 · `test_utils`: результаты по тегу, «текущий» результат — глобальный
`L` · волна **W5** · оценка **S**

**Причина.** `test_utils/common.go:116-160` — `resMap` ключуется тегом: дублирующиеся теги делят один
результат (второй замер перезаписывает первый, и в ответе оказывается одно значение на два запроса).
`test_utils/speedtest_utils.go:21-61` — глобальный `current` на процесс.

**Правки.**
1. `common.go:116-160` — ключ по индексу в `outboundTags`; на выходе — срез в исходном порядке.
2. `speedtest_utils.go:40-70` — обернуть в структуру `SpeedTestSession` (поле `current`, мьютекс), создавать
   на вызов `SpeedTest`; `SpTQuerier`/`CountryResults` тоже перенести в сессию.
3. Проверить вызывающих `SpeedTest` в `server.go` — передавать сессию.

**Код.**
```go
resByIndex := make([]*T, len(outboundTags))
...
store := func(index int, res *T) {
    resAccess.Lock()
    resByIndex[index] = res
    resAccess.Unlock()
}
```
```go
for index, tag := range outboundTags {
    ...
    go func(index int, t string) { /* … store(index, res) … */ }(index, tag)
}
```

**Совместимость.** Меняется только внутренний контракт тестового контура; формат ответа RPC (`results[]` в
порядке запроса) сохраняется — более того, теперь он честный.

**Тест.** `test_utils/common_test.go`: `runBatch` с `outboundTags = ["a","a"]` и пробой, возвращающей разное
значение по счётчику → в результате два разных значения; `["a","b","a"]` — три значения в порядке запроса.

**Риск.** Низкий (тестовый контур).

---

## Итог по части F

| ID | Волна | Оценка | Основная точка правки |
|---|---|---|---|
| V-C01 | W5 | S | `server.go:455-505, 580-600` |
| V-C02 | W5 | M | `server_swap.go:882-920`, новая `generationStillReferenced` |
| V-C03 | W5 | M | `internal/xray/gate.go:258-266` |
| V-C04 | W5 | M | `dispatch.go:12-160` |
| V-C05 | W5 | S | `server.go:444-506` |
| V-C06 | W5 | S | `test_utils/common.go:116-160`, `speedtest_utils.go:40-70` |
