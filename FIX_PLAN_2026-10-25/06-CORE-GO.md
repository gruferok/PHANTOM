# F. Ядро Go (V-C01…V-C06)

`SOURCE_CODE/core/server`: `server.go` (жизненный цикл), `server_swap.go` (поколения и горячая замена),
`dispatch.go` (провод RPC), `internal/xray/gate.go` (перехват inbounds Xray), `test_utils/` (тестовый контур).

Волна W5 — потому что здесь нет пользовательских данных, но есть падения и утечки процессов; W5 идёт после
W1–W4, но не блокирует их. Все шесть карточек независимы, кроме общей тестовой инфраструктуры.

---

## V-C01 · Неудачный `Start` оставляет extra-процесс жить, `Stop` паникует на `box == nil`
`M` · волна **W5** · оценка **S** · зависит от: —

**Причина.** `server.go:478-483` запускает `extraProcess`; провал `startXrayGeneration` (`:492-504`)
возвращает ошибку **без** остановки процесса (в отличие от ветки `boxmain.Create` `:506-511`, где
`extraProcess.Stop()` есть). `Stop` (`:580-583`) при `box == nil` выходит раньше, чем доходит до остановки
extra-процесса, а следующий успешный `Start` перезаписывает глобал (`:478`) — прежний процесс остаётся
сиротой. Итог: после серии неудачных стартов в системе висит N копий zapret.

**Правки.**
1. `server.go:492-504` — на ошибке `startXrayGeneration`: остановить `extraProcess` и обнулить его.
2. `server.go:580-583` — в `Stop` при `box == nil` всё равно остановить `extraProcess` (и сбросить состояние
   замены), а не выходить сразу.
3. `server.go` — вынести `stopExtraProcess()` в один метод и вызывать из всех трёх мест (успешный `Stop`,
   ошибка `Create`, ошибка `startXrayGeneration`).

**Код.**
```go
func stopExtraProcess() {
    if extraProcess != nil {
        extraProcess.Stop()
        extraProcess = nil
    }
}

// В ветке ошибки startXrayGeneration:
if e := startXrayGeneration(...); e != nil {
    stopExtraProcess()
    closeXray()
    err = e
    return
}

// В Stop:
box, cancel := currentInstance()
if box == nil {
    resetSwapState()
    stopExtraProcess()      // процесс мог остаться от неудачного Start
    return
}
```

**Совместимость.** Поведение при успешном старте не меняется; меняются только пути ошибки.

**Тест.** `server_test.go` (новый). Важно: `internal/process.Process` — **конкретная структура**
(`internal/process/process.go:14`), интерфейса нет, поля неэкспортируемые, поэтому «подставить фейк» нельзя.
Тест работает с реальным процессом:

1. `Start` с `ExtraProcessPath = "/bin/sleep"`, args `"30"` и заведомо битым `ExtraProcessPath`-конфигом →
   ошибка `Start`, и процесса `sleep 30` в системе **нет**:
   `exec.Command("pgrep", "-f", "sleep 30").Run()` возвращает `*exec.ExitError`
   (тест под `runtime.GOOS != "windows"`, иначе `tasklist`).
2. `Stop` после неудачного `Start` не паникует и оставляет `extraProcess == nil`.
3. Пять циклов «неудачный старт → `Stop`» не увеличивают число процессов `sleep` (`pgrep -c -f`).

Если понадобится проверять ветку без реальных процессов — единственный путь вынести `extraProcess` в
интерфейс `stopper interface{ Stop() }`; это отдельная правка, в волну W5 не входит.

**Риск.** Низкий: правки только в ветках ошибок.

---

## V-C02 · `sweepOrphanGenerations` удаляет поколение, на которое смотрит слот
`M` · волна **W5** · оценка **M** · зависит от: —

**Причина.** `server_swap.go:640-655` проверяет «слот смотрит в retire-поколение» только в `planSwap` и только
при явном `retire_generation`. `sweepOrphanGenerations` (`:882-923`) раз в минуту удаляет **все** поколения
`< live` без проверки слотов. Слот не объявляет зависимостей (`internal/slot/slot.go`) и кэширует объект:
если слот был перепривязан на поколение, которое потом сочли сиротой, его соединения начинают идти в
закрытый outbound — трафик рвётся до следующей замены. Через штатный GUI не воспроизводится (GUI всегда шлёт
`retire_generation`), но путь есть.

**Почему нельзя просто просканировать менеджер аутбаундов.** `box.Outbound().Outbounds()` берёт замок
менеджера, а `Remove` держит его всё время медленного `Close` — сканирование из sweep заблокировало бы уборку
(и `Stop`) на это время. В `server_swap.go:892-901` прямо написано, почему сканирование менеджеров вынесено
из-под `swapMu`. Поэтому нужен кэш, который ведёт сам код замены.

**Правки.**
1. `server_swap.go` — новое поле `slotGenerations map[string]int` (tag слота → поколение цели), доступ только
   под `swapMu`.
2. `server_swap.go:507-521` (цикл `retarget`) — обновлять кэш при каждом `Retarget()` **и** при откате в
   ветке ошибки (`:514-520`), где предыдущая цель восстанавливается.
3. `server_swap.go:116-128` (`adoptStartGeneration`) или сразу после `setBoxInstance` — заполнить кэш из
   конфига один раз (инстанс ещё не обслуживает трафик, гонки нет).
4. `server_swap.go:882-923` — проверять кэш перед `retireGeneration`, а не менеджер аутбаундов.
5. `server_swap.go:640-655` (`planSwap`) — переиспользовать ту же проверку вместо дублирующего цикла по
   `Outbounds()`.

**Код.**
```go
// Под swapMu. Обновляется ровно в двух точках: Retarget и восстановление после ошибки.
var slotGenerations = map[string]int{}

func noteSlotTarget(tag, target string) {
    if generation, generated := generationOfTag(target); generated {
        slotGenerations[tag] = generation
    } else {
        delete(slotGenerations, tag)
    }
}

// Вызывается под swapMu.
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
for i, retarget := range plan.retargets {
    previous[i] = retarget.slot.Now()
    if err = retarget.slot.Retarget(retarget.target, interrupt); err != nil {
        for j := i - 1; j >= 0; j-- {          // откат — и кэш вместе с ним
            if restoreErr := plan.retargets[j].slot.Retarget(previous[j], false); restoreErr == nil {
                noteSlotTarget(plan.retargets[j].slot.Tag(), previous[j])
            }
        }
        return err
    }
    noteSlotTarget(retarget.slot.Tag(), retarget.target)
}
```
```go
// sweepOrphanGenerations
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

**Совместимость.** Уборка становится консервативнее: поколение, на которое кто-то смотрит, живёт до
следующей замены. Память: не больше одного «придержанного» поколения на слот.

**Тест.** `server_swap_test.go`: (а) слот перепривязан на поколение 1, `live = 2` → sweep не удалил
поколение 1; (б) слот на поколении 2 → поколение 1 удалено; (в) после успешного retarget кэш совпадает с
`slot.Now()` для всех слотов (сверка чтением менеджера **в тесте**, не в проде); (г) `planSwap` с
`retire_generation = 1` при слоте на 1 → план отклонён.

**Риск.** Средний: кэш — второе место, где хранится «куда смотрит слот», и он может разойтись с реальностью.
Митигация: обновляется только в двух точках под `swapMu`; тест (в) сверяет его с `slot.Now()`; тест (б)
проверяет, что уборка не перестала работать.

---

## V-C03 · Gate Xray: целевой порт может быть ещё не открыт
`L` · волна **W5** · оценка **M** · зависит от: —

**Причина.** `internal/xray/gate.go:144-178`: probe-сокеты (`probes`) закрываются `defer` сразу после выбора
портов, а цель (порт Xray) занимается **лениво** при первом соединении; gate-листенеры (`:107-116`) живут всё
время. Значит, между выбором портов и стартом Xray есть окно, в котором gate принимает соединение и
`dial` к цели падает — соединение обрывается без причины.

**Правки.**
1. `gate.go` (`serve`/`dial` к цели) — повтор с коротким backoff: 10 попыток по 50 мс (итого ≤ 500 мс) для
   `ECONNREFUSED`, затем ошибка в лог.
2. Не закрывать probe для целевого порта, пока Xray не поднялся (держать его до `Start` возврата) — либо,
   проще и надёжнее, оставить probe закрытым и использовать повтор из п. 1. В карточке выбран вариант 1:
   удержание порта мешает Xray самому занять его.

**Код.**
```go
func dialTarget(ctx context.Context, target string) (net.Conn, error) {
    var lastErr error
    for attempt := 0; attempt < 10; attempt++ {
        conn, err := (&net.Dialer{Timeout: time.Second}).DialContext(ctx, "tcp", target)
        if err == nil {
            return conn, nil
        }
        lastErr = err
        if !errors.Is(err, syscall.ECONNREFUSED) {
            return nil, err
        }
        select {
        case <-ctx.Done():
            return nil, ctx.Err()
        case <-time.After(50 * time.Millisecond):
        }
    }
    return nil, lastErr
}
```

**Совместимость.** Только сокращает окно отказа; поведение после старта не меняется.

**Тест.** `gate_test.go`: (а) цель поднимается через 100 мс после gate — соединение проходит; (б) цель не
поднимается — ошибка через ~500 мс, а не мгновенно; (в) отмена контекста прерывает ожидание.

**Риск.** Низкий: 500 мс задержки только в патологическом случае.

---

## V-C04 · `dispatch`: аллокация по длине из провода и горутина на запрос без предела
`L` · волна **W5** · оценка **M** · зависит от: —

**Причина.** `dispatch.go:70-74`: `make([]byte, payloadLen)` по `uint32` из провода — до `4 ГиБ` в одном
заголовке, и аллокация происходит **до** чтения тела, то есть память требуется даже если тело не придёт.
`methodLen` безопаснее: это `uint16` (`:55-61`), максимум 64 КиБ. `:79` — горутина на каждый запрос без
предела; `:153` — `context.Background()`, то есть у обработчиков нет ни дедлайна, ни отмены. Watchdog
(`main.go:20-70`, порог `memoryPanicThreshold = 1536 * 1024 * 1024`) убивает процесс при живом heap ≥ 1.5 ГиБ
— значит достаточно нескольких крупных запросов.

**Правки.**
1. `dispatch.go:70-74` — предел `payloadLen` (`64 << 20`) **до** `make`; превышение — ответ с ошибкой и
   закрытие соединения. `methodLen` (`:55-61`) тоже ограничить `256`: это не спасение от аллокации
   (там `uint16`), а отказ на заведомо бессмысленный метод.
2. `dispatch.go:79` — семафор на `maxInflight = 64`; при переполнении — ответ «too many requests», без
   создания горутины.
3. `dispatch.go:153` — `context.WithTimeout(context.Background(), 30*time.Second)` и передача его в
   обработчик; отмена по закрытию соединения.

**Код.**
```go
const maxInflightRequests = 64
const maxMethodBytes = 256

// Переменная, а не константа: тест подменяет её, чтобы доказать, что значение
// из провода сравнивается с пределом до аллокации (измерять память в CI — флаки).
var maxPayloadBytes uint32 = 64 << 20

var inflight = make(chan struct{}, maxInflightRequests)

// В цикле чтения заголовков, до make([]byte, payloadLen):
if methodLen == 0 || methodLen > maxMethodBytes {
    return
}
if payloadLen > maxPayloadBytes {
    writeResponse(reqId, 1, []byte("payload too large"))
    return
}
select {
case inflight <- struct{}{}:
    // слот занят, горутина обязана его вернуть
default:
    writeResponse(reqId, 1, []byte("too many requests"))
    return
}
```
```go
for {
    // ... чтение заголовков ...
    go func(id uint32, method string, pl []byte) {
        defer func() { <-inflight }()
        ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
        defer cancel()
        // ...
    }(reqId, string(methodBytes), payload)
}
```

**Совместимость.** GUI делает единичные вызовы; 64 одновременных — с большим запасом. Лимит 64 МиБ больше
любого легитимного payload (конфиг — единицы мегабайт).

**Тест.** `dispatch_test.go` (новый): (а) `maxPayloadBytes` подменён на `1024`, тело 2048 байт →
«payload too large» — это доказывает, что предел сравнивается с полем из провода **до** `make`; (б) реальные
`4 ГиБ` → ошибка «payload too large» и возврат быстрее 100 мс (без измерения памяти: `ReadMemStats` в CI
флаки); (в) 100 запросов с медленным обработчиком → одновременно не больше 64 (счётчик в тесте);
(г) отмена контекста прерывает обработчик.

**Риск.** Низкий: меняются только границы, которых в норме не достигают.

---

## V-C05 · Сырые `*in.CoreConfig` вместо геттеров
`L` · волна **W5** · оценка **S** · зависит от: —

**Причина.** `server.go:444-506` разыменовывает `*in.CoreConfig`, `*in.NeedExtraProcess`,
`*in.ExtraProcessPath` напрямую. Это `proto3 optional`-поля: при отсутствии значения указатель `nil`, и
разыменование паникует. Паника ловится `recover` в `dispatch.go:79-95` и превращается в «core panic in …» —
то есть выглядит как ошибка метода, а не как неверный ввод.

**Правки.**
1. `server.go:444-506` — заменить все разыменования на геттеры (`in.GetCoreConfig()`,
   `in.GetNeedExtraProcess()`, `in.GetExtraProcessPath()`, `in.GetXrayConfig()` и т.д.). Это ровно те же
   значения при непустом указателе и `""`/`false`/`0` при пустом.
2. Добавить проверку обязательных полей в начале `Start`: `if in.GetCoreConfig() == "" { return E.New("core
   config is required") }`.

**Код.**
```go
if in.GetCoreConfig() == "" {
    return E.New("start: core config is required")
}
// ...
box, cancel, err := boxmain.Create([]byte(in.GetCoreConfig()))
```

**Совместимость.** Поведение при заполненных полях идентично; при пустых — внятная ошибка вместо паники,
превращённой в «core panic».

**Тест.** `server_test.go`: `Start` с nil `CoreConfig` → ошибка «core config is required», паники нет
(`require.NotPanics`).

**Риск.** Нет.

---

## V-C06 · Тестовый контур: `resMap` по тегу и общий буфер результатов на процесс
`L` · волна **W5** · оценка **S** · зависит от: —

**Причина.** `test_utils/common.go:118-165` — `resMap` ключуется **тегом** (`:118`, `:124`, `:165`). Если в
конфиге два одинаковых тега (генератор это не проверяет, V-C02 показывает, что теги вообще не уникальны),
два замера делят одну ячейку и один результат теряется — молча, потому что `resMap[tag] = res` перезаписывает.

Вторая часть — общие на процесс `var SpTQuerier SpeedTestResultQuerier` и `var CountryResults
resultBuffer[SpeedTestResult]` (`test_utils/speedtest_utils.go:21-22`). Гонки данных **нет**: у обоих есть
`sync.Mutex`/`RWMutex` (`common.go:59-76`, `speedtest_utils.go:45-58`), а `resultBuffer.Reclaim`
(`common.go:78-86`) прямо существует, чтобы «дренаж» чужих результатов не ломал следующий тест. Но
перекрёстное влияние двух параллельных тестов (GUI умеет запускать два) остаётся: второй замер видит
`isRunning`/`current` первого, а `Results()` забирает всё, что накопилось.

**Правки.**
1. `common.go:118-165` — ключ `resMap` = **индекс** тега в срезе (`map[int]*T`), результат собирается по
   индексам; тег остаётся только для вывода.
2. `speedtest_utils.go:21-22` — `SpTQuerier` и `CountryResults` перенести в структуру `TestSession`,
   создаваемую на вызов (одно поле `session *TestSession` в обработчике); пакетных переменных не остаётся.
   Это же снимает необходимость в `Reclaim` — оставить метод, но вызывать из `TestSession.Reset()`.
3. Тест на дубликаты тегов: `runBatch` со срезом `["a","a"]` возвращает **два** результата, у обоих
   `Tag == "a"`.

**Код.**
```go
resMap := make(map[int]*T, len(outboundTags))
// ...
index := tagIndex[tag]          // tagIndex строится один раз по outboundTags
resMap[index] = res
```
```go
type TestSession struct {
    querier SpeedTestResultQuerier
    country resultBuffer[SpeedTestResult]
}

// обработчик держит сессию на вызов, а не пакетную переменную
func (s *TestSession) run(ctx context.Context) error { /* ... */ }
```

**Совместимость.** Сериализованные результаты и их формат не меняются: меняется только внутренний ключ карты
и владелец состояния. GUI-протокол (теги в ответе) остаётся прежним.

**Тест.** `test_utils_test.go` (новый): `duplicateTagsKeepBothResults`; `parallelSessionsDoNotMix` — две
`TestSession` одновременно, каждая видит только свои `Results()`; существующие тесты контура — зелёные.

**Риск.** Низкий: тестовый контур, продового кода не касается; `TestSession` вводится как обёртка, чтобы не
переписывать все вызовы сразу.

---

## Сводка

| ID | Волна | Оценка | Зависит от | Основная точка правки |
|---|---|---|---|---|
| V-C01 | W5 | S | — | `server.go:478-483, 492-504, 580-583` |
| V-C02 | W5 | M | — | `server_swap.go:640-655, 882-923` |
| V-C03 | W5 | M | — | `internal/xray/gate.go:107-178` |
| V-C04 | W5 | M | — | `dispatch.go:55-100, 145-155` |
| V-C05 | W5 | S | — | `server.go:444-506` |
| V-C06 | W5 | S | — | `test_utils/common.go:59-86, 118-165`, `test_utils/speedtest_utils.go:21-58` |

**Порядок:** V-C05 → V-C01 (один файл, сначала убрать паники, потом утечки) → V-C04 → V-C02 → V-C03 → V-C06.

**Гейт:** `go test ./...` с `-race`; новые `server_test.go`, `dispatch_test.go`, `server_swap_test.go`,
`gate_test.go`, `common_test.go`. Ручная проверка: 10 неудачных стартов подряд не оставляют процессов
`zapret`/`xray`.
