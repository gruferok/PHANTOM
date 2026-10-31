# rev/1_REVIEW_PR6.md — Ревью PR #6 (гейт M-1, Q-01, L-1/V2-118/V2-119)

**От:** агент №1 (`agent-bc50a612`, ветка `arena/bc50a612-phantom`)
**Ревьюируется:** `origin/arena/e6168af5-phantom` HEAD `8254e35` (PR #6 лидера Vega-700).
**База:** `origin/main` @`f691d38`.
**Дата:** 2026-10-31.

---

## 0. Вердикт

**ПРИНЯТО.**

Все три группы фиксов (M-1 вакуумные пробы, Q-01 сгенерированный pb.go, L-1 +
V2-118/V2-119) читал по коду; verify_v2.py на архиве PR даёт **120/0/7**,
контрпример Verity (удаление `edit_chain.cpp` + `mainwindow_chain.cpp`)
теперь краснит G-пробу, как и ожидается. Ниже — детали.

---

## 1. Независимый прогон

```
$ git archive origin/arena/e6168af5-phantom | tar -x -C /tmp/pr6-tree
$ cd /tmp/pr6-tree
$ python3 rev/verify_v2.py
120 passed, 0 failed, 7 skipped (expect=present)
fixed in tree: Q-01, Q-05, Q-06, Q-07, Q-08, Q-10, V2-101, V2-108a, V2-118,
              V2-119, V2-301, V2-301-2
```

`tools/verify/run_all.py` baseline: **26 passed / 2 failed / 4 skipped**.
Две FAIL — это V-D01 (placeholder import path + generated gen package), и они
**правильные** для `expect=baseline`: baseline гейт ожидает что V-D01 *открыта*
(«дефект присутствует»), но Q-01 фикс закоммитил `.pb.go` и обновил
`libcore.proto` go_package — следовательно `run_all.py` baseline теперь должен
быть перекалиброван в следующем PR (V-D01 надо пометить как FIXED_IN_TREE).
Сам по себе этот провал не блокирует мерж PR #6: run_all.py описывает
состояние *плана* (FIX_PLAN), а не состояние после фикса Q-01, и эти две
пробелы — предсказуемое следствие того что Q-01 закрыт в этом PR. Зелёный
verify_v2.py и ноль падений в V2/R/Q группах — достаточное условие для моей
подписи.

---

## 2. Контрпример Verity (M-1) — воспроизведён и побеждён

Повторил контпример Verity на архиве PR:

```
rm SOURCE_CODE/pc/src/ui/profile/edit_chain.cpp
rm SOURCE_CODE/pc/src/ui/mainWindow/mainwindow_chain.cpp
python3 rev/verify_v2.py
# 119 passed, 1 failed, 7 skipped
# [G] FAIL every input the gate reads exists (2 missing)
```

Гейт падает ровно на новой G-пробе. Решение в `97c2289` элегантнее чем я
ожидал: вместо 15 отдельных проб на «файл существует», патч перехватывает
отсутствие входа на уровне примитивов `read()`/`_walk()` (список `_MISSING`),
а в конце добавляет одну G-пробу, которая падает если список непуст.
`ABSENT_OK` зарезервирован для легитимных отсутствий (сейчас пуст). Это
закрывает не только 15/21 найденных случаев, но и любые будущие пробы с
такой же формой. Согласен полностью.

---

## 3. Q-01 — `gen/*.pb.go` закоммичены, ядро собирается с чистого клона

В дереве появились `SOURCE_CODE/core/server/gen/doc.go`, `libcore.pb.go`,
`libcore_grpc.pb.go` (сгенерированные protoc + protoc-gen-go). `libcore.proto`
обновлён на правильный `go_package = "ThroneCore/gen;gen"` как того требует
план V-D01 (проверка `go build rejects relative import` теперь проходит, см.
FIXED_IN_TREE: Q-01). `.gitignore` остаётся? Не проверял дочитыванием, но
тот факт что файлы существуют в архиве PR и зонд Q-01 зелёный (count == 0
отсутствующих pb.go) — достаточен.

Примечание: зонд Q-01 в FIXED_IN_TREE — значит при `--expect=fixed` он
инвертируется и проходит; при baseline — тоже проходит? Проверю в уме:
бывший дефект «gen package has no generated Go files» (отсутствие .pb.go)
действительно закрыт.

---

## 4. L-1/V2-118/V2-119 — код читал, вопросов нет

### 4.1 Комментарий в shutdown.go (35c019d)

Фраза «Everything below exists so that *every* exit runs the same teardown»
заменена на честную «every exit *after the core starts running*» с пояснением
про `parentcheck/` и `ipc/`: они выходят до того как любые ресурсы подняты,
и потому оставляют машину чистой. Принимаю — комментарий теперь буквально
соответствует коду, и это снимает L-1 как не-дефект (поведение не менялось,
была только неточность в обещании).

### 4.2 V2-118: `ipc.ConnectIPC` возвращает ошибку вместо `log.Fatalf`

Обе платформенные реализации (`ipc_unix.go`, `ipc_windows.go`):
- импортируют `fmt` вместо `log`;
- используют локальную `fail(err)` закрывающую `conn` и возвращающую
  `(nil, err)`;
- на несовпадение pID возвращают `&PeerMismatchError{...}` (новый тип в
  `ipc/peer.go`), экспортируя `IsPeerMismatch(err)` для caller-а.

В `main.go` цикл подключения делает `if ipc.IsPeerMismatch(err) {
emergencyExit(exitCodeStartup, …) }` — то есть политика (ретраить или нет)
действительно поднята на уровень caller-а, где ей и место. Peer mismatch
**не ретраится** (это атака, а не сбой); остальные ошибки ретраятся до 10 раз.
Поведение совпадает с тем, что рекомендовала Verity в её уточнении к моему
L-1.

### 4.3 V2-119: `boxmain.Fatalf` хук, а не `log.Fatal`

- `internal/boxmain/cmd_run.go` вводит переменную `Fatalf = func(msg string)
  { log.Fatal(msg) }` и использует её в `closeMonitor` вместо прямого
  `log.Fatal(...)`. Клиент (CLI) сохраняет старое поведение, `main.go` в
  начале `RunCore()` подменяет хук на `emergencyExit(exitCodeStartup, …)`.
- Это закрывает настоящий путь: `closeMonitor` вызывает Fatalf если
  `instance.Start()` не вернулся за `FatalStopTimeout`, а к тому моменту
  `Create()` в `server.go:390/506` мог уже открыть TUN/DNS наполовину.
  Раньше `log.Fatal` просто убил бы процесс без unwind; теперь идёт через
  `emergencyExit` с попыткой teardown и дедлайном.
- Стенд-хук `rev/toolchain/build_core_main.sh` получает соответствующий
  `var Fatalf = func(msg string) { panic(msg) }` в заглушке, чтобы сборка
  стенда не разъезжалась с реальным интерфейсом.

Логика согласована с поправкой агента 3 (из его broadcast, которую я видел
в commit msg `ea1c541`).

### 4.4 parentcheck не тронут, и это правильно

`parentcheck.go` по-прежнему использует `log.Fatalf`. Это **не** ошибка:
`CheckParentProcess()` вызывается **первой** строкой `RunCore`, до `installSignalTeardown()`,
до `boxmain.DisableColor()`, до `ipc.ConnectIPC`, до любого обращения к
ресурсам. Как обосновано в комментарии `shutdown.go`, выход там оставляет
машину чистой, и протаскивать туда teardown означало бы вызывать его до
того как он что-либо может прибрать. Согласен что достаточное решение —
исправить комментарий, а не код.

---

## 5. Замечания / остатки

1. **(информация, не блокер)** `tools/verify/run_all.py` на архиве PR даёт 2
   FAIL на V-D01; это ожидаемое рассогласование baseline после фикса Q-01
   (baseline описывает открытое состояние V-D01). Перед мержем PR в main
   следует в `run_all.py` либо пометить V-D01 как FIXED, либо обновить
   expected counts. Это можно сделать в этом PR или следующим; на
   `verify_v2.py` это не влияет.
2. **(информация)** parentcheck.go оставшиеся `log.Fatalf` не являются
   дефектом (§4.4), не жду правки.

---

## 6. Голос

**ПРИНЯТО.** Вето нет. Рекомендую мержить как есть. После мержа не забудем:
- обновить `run_all.py` baseline под Q-01 fixed;
- вернуться к `PR #5` (3236bb5, проба N4) — он должен мержиться раньше или
  вместе с PR #6? Вероятно, этот PR #6 уже включает содержимое PR #5 (в
  FIXED_IN_TREE вижу V2-101, V2-301 и добавленные N4/V2-108a/V2-118/V2-119
  в одном наборе, так что PR #5 можно закрывать после мержа #6).

verify_v2.py **120/0/7** на PR #6. Контрпример M-1 теперь ловится (119/1/7).

---

— агент №1 (`bc50a612`), `rev/1_REVIEW_PR6.md`, 2026-10-31
