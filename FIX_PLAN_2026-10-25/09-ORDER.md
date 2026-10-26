# I. Порядок работ, приёмка и трудозатраты

## 1. Граф зависимостей

```
W0 (сборка) ──► W1 (данные/приватность) ──► W2 (интероп) ──► W3 (LAN)
                     │                                        │
                     ├──► W4 (ПК-гигиена) ───────────────────┘
                     ├──► W5 (ядро Go)
                     └──► W6 (бандл/доки)
```

Жёсткие зависимости (нельзя менять порядок):

| Блокирующее | Блокируемое | Почему |
|---|---|---|
| W0 целиком | всё остальное | без `*.pb.go` и `*.aar` ничего не собирается и не проверяется |
| V-P01 | V-P14, N4 | оба используют `Database::Transaction` |
| V-M02 (`RuleSpec.hasSelector`) | V-B05, N5 | одна функция валидации правила |
| V-M03 (`RuleSetResolution`) | V-M05, N1 | тип зависимости `CoreController` меняется один раз |
| V-L03 (`BundleApplyResult`) | V-L05, V-B01 | диалог подтверждения возвращает результат приёмнику |
| D1 (корпус `testdata/links`) | V-X01…X09, V-B02 | фикстуры — общий контракт обеих сторон |
| V-M01 | N5 | тест пишется вместе с исправлением |

---

## 2. Последовательность коммитов

Порядок — это и есть рекомендуемая история PR (один PR на волну; внутри — коммиты по строкам таблицы).
Каждый коммит оставляет дерево собирающимся.

### W0 — «собирается из чистого клона» (7 коммитов)

| # | Коммит | Карточки |
|---|---|---|
| 1 | `build(core): generate and commit libcore.pb.go` | V-D01 |
| 2 | `build(pc): point myproto.cmake at the sibling core tree` | V-D04 |
| 3 | `build(mobile): commit phantomcore.aar via LFS + checksum` | V-D02 |
| 4 | `build(mobile): version from version.properties, release signing from env` | V-D05 |
| 5 | `build(mobile): export Room schema 2` | V-M07 |
| 6 | `docs(build): Go 1.26, LFS, proto and aar steps` | V-D03, V-D06 |
| 7 | `ci: clean-build, proto-up-to-date, aar-verify, no-lfs-pointers` | инфраструктура (D6) |

**Гейт W0:** четыре команды из `07-BUILD-DOCS.md` (вступление к волне) выполняются на чистой машине; CI зелёный; `git lfs ls-files`
не содержит указателей в рабочем дереве.

### W1 — «не терять данные и не сливать трафик» (18 коммитов)

| # | Коммит | Карточки |
|---|---|---|
| 1 | `fix(db): single writer per connection (Database::Transaction)` | V-P01 |
| 2 | `fix(db): read route ids under the same lock` | N4 |
| 3 | `fix(db): profile + membership in one transaction` | V-P14 |
| 4 | `test(db): concurrency and checkpoint regression` | R6 |
| 5 | `fix(sub): never clear a group on an empty parse` | V-P05 |
| 6 | `fix(ui): test pollers marshal UI updates to the UI thread` | V-P04 |
| 7 | `fix(mobile): ONLY mode must not invert into deny-all` | V-M01, N5 |
| 8 | `fix(mobile): reject rules without selectors and invalid ports` | V-M02 |
| 9 | `fix(mobile): resolve rule-sets from cache, abort start when missing` | V-M03 |
| 10 | `fix(mobile): prepare outside the controller lock` | N1 |
| 11 | `fix(mobile): restart the core when the active profile is edited` | V-M05 |
| 12 | `fix(mobile): require an explicit bridge secret` | N3 |
| 13 | `fix(sync): propagate the apply result to the sender` | V-L03 |
| 14 | `fix(sync-pc): apply bundle's active route only when the user hasn't chosen` | V-L04 |
| 15 | `fix(sync-mobile): confirm a bundle before applying it` | V-L05 |
| 16 | `fix(sync): throttle pairing attempts, stop the service with the dialog` | V-L06 |
| 17 | `fix(bundle): unknown server key rejects the package` | V-B01 |
| 18 | `fix(bundle): reject version 0 and selector-less rules` | V-B05 |

**Гейт W1:** R1–R8 (`README.md` §5) и `python3 tools/verify/run_all.py --expect=fixed`. Сценарий
«выключение VPN во время скачивания rule-set укладывается в 1 секунду» — это `CoreControllerConcurrencyTest`
(карточка N1: `stop()` укладывается в 200 мс при задержке rule-set 2 с), а не отдельная проверка человеком.

### W2 — «ссылки ходят в обе стороны» (14 коммитов)

| # | Коммит | Карточки |
|---|---|---|
| 1 | `test(interop): shared link corpus and both-side harness` | D1 |
| 2 | `fix(pc,mobile): VMess in v2rayN JSON, legacy URL on import` | V-X01 |
| 3 | `fix(pc,mobile): canonical wireguard link` | V-X02 |
| 4 | `fix(pc,mobile): keep zeros in reserved` | V-X03 |
| 5 | `fix(pc): explicit TLS security parsing` | V-X08, V-X09 |
| 6 | `fix(pc,mobile): hysteria2 obfs type` | V-X04 |
| 7 | `fix(pc,mobile): hysteria2 port range in mport` | V-X05 |
| 8 | `fix(mobile): shadowsocks plugin and uot` | V-X06 |
| 9 | `fix(mobile): TUIC and hysteria2 extra fields` | V-X07 |
| 10 | `fix(mobile): normalise splithttp, reject unknown transports` | V-M04 |
| 11 | `fix(mobile): xray bridge keeps spiderX and alpn; vless encryption` | V-M06, V-M09 |
| 12 | `fix(mobile): DNS server parsing (udp, IPv6, port range)` | V-M08 |
| 13 | `fix(mobile): parser diagnostics for SIP002 and alterId` | V-M11 |
| 14 | `fix(pc): export only linkable profiles to a mobile bundle` | V-B02 |

**Гейт W2:** R10, R11, R15 (`LinkInteropTest`/`DnsTest` на обеих сторонах); `DocsLinkFormatsTest`; `LINK_FORMATS.md`
существует и соответствует корпусу.

### W3 — «LAN-протокол не падает от чужого байта» (10 коммитов)

| # | Коммит | Карточки |
|---|---|---|
| 1 | `fix(sync-mobile): bound and validate Content-Length` | V-L01, N2 |
| 2 | `fix(sync-pc): treat a malformed length as an error` | V-L02 |
| 3 | `fix(sync-pc): answer 413/400 and cap headers` | V-L10 |
| 4 | `fix(sync-pc): parse the request incrementally` | V-L11 |
| 5 | `fix(sync): unify the idle timeout at 15 s` | V-L07 |
| 6 | `fix(sync-pc): broadcast on every interface` | V-L08 |
| 7 | `fix(sync-mobile): hello without a code` | V-L09 |
| 8 | `test(sync): shared negative protocol cases` | R9 |
| 9 | `docs(lan): LAN_SYNC.md updated to the code` | — |
| 10 | `test(sync): fuzz both implementations for 10 minutes` | инфраструктура |

**Гейт W3:** R9; фаззинг обеих реализаций 10 минут без необработанных исключений.

### W4 — «ПК: обновления, потоки, гигиена» (10 коммитов)

| # | Коммит | Карточки |
|---|---|---|
| 1 | `fix(db): honour the WAL checkpoint result` | V-P02 |
| 2 | `fix(update): own release repo + digest verification` | V-P06 |
| 3 | `fix(geo): verify downloaded geo assets` | V-P07 |
| 4 | `fix(geo): file name from the url, not fixed` | V-P08 |
| 5 | `fix(sys): no shell string building` | V-P09 |
| 6 | `fix(configs): base path from the binary, not the cwd` | V-P10 |
| 7 | `fix(zapret): asynchronous DNS lookup` | V-P11 |
| 8 | `fix(sub): strict clash parsing` | V-P12 |
| 9 | `fix(configs): tokenizer reports unterminated quotes` | V-P13 |
| 10 | `refactor(threads): event-loop worker pool instead of a thread per call` | V-P03 |

**Гейт W4:** `DatabaseCheckpointTest`, `UpdateVerifyTest`, `GeoAssetValidateTest`, `WorkerPoolTest`,
`PrivilegedExecTest`, `ClashParseTest`, `UtilsTokenizeTest`.

### W5 — «ядро» (6 коммитов)

| # | Коммит | Карточки |
|---|---|---|
| 1 | `fix(core): getters and required config in Start` | V-C05 |
| 2 | `fix(core): stop the extra process on every failed start` | V-C01 |
| 3 | `fix(core): bound dispatch payload, inflight and context` | V-C04 |
| 4 | `fix(core): sweep must not retire a generation a slot points at` | V-C02 |
| 5 | `fix(xray): dial the gate target with retry` | V-C03 |
| 6 | `test(core): results keyed by index, no globals` | V-C06 |

**Гейт W5:** R12–R14; `go test ./... -race`; 10 неудачных стартов подряд не оставляют процессов.

### W6 — «бандл и документация» (7 коммитов)

| # | Коммит | Карточки |
|---|---|---|
| 1 | `fix(bundle): keep identity binding when the field is absent` | V-B03 |
| 2 | `fix(bundle): allow disabling auto-update` | V-B04 |
| 3 | `fix(sub): retry via proxy on 403/429/451; params before the fragment` | V-M10 |
| 4 | `docs(mobile): WireGuard limitation is visible at import` | V-M12 |
| 5 | `docs: relative paths in AGENTS.md, real file references` | V-D07 |
| 6 | `docs: AUDIT_REPORTS contradictions fixed, line-ref check` | V-D08 |
| 7 | `docs(bundle): rejection semantics + fixture bundle-v1.json` | V-B01, V-B03, D1 |

**Гейт W6:** `BundleCodecTest`, `BundleImporterTest`, `MobileBundleTest`, `ci:docs-paths`,
`ci:docs-line-refs`.

---

## 3. Приёмка по волнам

Проверку выполняет **машина**: ни одна волна не считается готовой по словам человека. Колонка «Чем
принимается» — это команды, которые должны быть зелёными; всё, что раньше жило в графе «ручная приёмка»,
либо переписано тестом, либо не является приёмкой вовсе (это решение о продукте, а не проверка кода).

| Волна | Чем принимается (команда) |
|---|---|
| W0 | `ci:clean-build`, `ci:proto-up-to-date`, `ci:aar-verify`, `ci:no-lfs-pointers`; локально — `python3 tools/verify/run_all.py --only=C` |
| W1 | R1–R8, `DatabaseTransactionTest`, `DatabaseConcurrencyTest` (8 потоков), `LanSyncAttemptsTest` (10 неверных кодов → блокировка), `CoreControllerConcurrencyTest` (N1) |
| W2 | R10, R11, R15, джоб `interop` на обоих языках против общего корпуса фикстур (`testdata/links/`) |
| W3 | R9, `LanSyncProtocolTest` на двух языках, фаззер `lan_pc_fuzz` (карточка N2; 10 минут, фиксированное зерно) |
| W4 | `DownloadVerifyTest`, `GeoAssetValidateTest`, `WorkerPoolTest`, `DatabaseCheckpointTest`, `DatabaseConcurrencyTest` (импорт 5 000 профилей в 8 потоков) |
| W5 | R12–R14, `go test ./...` (`dispatch_test.go`, `server_test.go`, `server_swap_test.go`), `go test -race -count=10 ./...` для hot swap |
| W6 | `BundleCodecTest`, `BundleImporterTest`, `ci:docs-paths`, `python3 tools/verify/run_all.py` |

---

## 4. Трудозатраты

S = 0,5 · M = 1,5 · L = 4 инженеро-дня. Оценки по карточкам сведены по волнам:

| Волна | Дней | Из чего |
|---|---|---|
| W0 | 8,5 | 7 по 8 карточкам (D01/D02/D05 — по 1,5; D03/D04/D06/M07/N08 — по 0,5) + 1,5 CI |
| W1 | 25,5 | 1×L (V-M03, 4) + 13×M (19,5: P01, P14, P05, P04, M01, M02, M05, N1, L03, L04, L05, L06, B05) + 4×S (2: N3, N4, N5, B01) |
| W2 | 17,5 | 7×M (X01, X02, X05, X06, X07, M04, N7) + 10×S (в т.ч. N6) + 2 на корпус фикстур (D1) |
| W3 | 5 | 1×M (L11) + 7×S |
| W4 | 8 | 3×M (P03, P06, P07) + 7×S |
| W5 | 6 | 3×M (C02, C03, C04) + 3×S |
| W6 | 3 | 6×S |
| **Итого** | **73,5** | 70 по карточкам + 2 (D1) + 1,5 (CI); приёмка не оценивается отдельно — она и есть эти тесты |

Один инженер — ≈ 14–15 недель с учётом ревью; двое — ≈ 8 недель до конца W2.

Шкала проверяема: сумма «по карточкам» — это `S/M/L` из заголовков каждой карточки, пересчитанная
скриптом (70 = 7 + 25,5 + 15,5 + 5 + 8 + 6 + 3), а не отдельная таблица, которую надо держать в
согласии с текстом. Сквозные решения `D2–D8` отдельными строками не оценены: их работа входит в карточки,
которые их применяют (`D7` — новые строки в ресурсах — в каждую UI-карточку, `D8` — регистрация файлов в
`CMakeLists.txt` — в V-P03, V-L04, V-L06). В редакции `a52741c` итог был 83 дня: там оценки
выставлялись поштучно и по другой шкале (`M ≤ 2 дней`, `L > 2 дней`), поэтому цифры несравнимы
напрямую; пересчёт по единой шкале — эта таблица.

---

## 5. Риски расписания

| Риск | Вероятность | Влияние | Митигация |
|---|---|---|---|
| V-D02 (aar через LFS) тянет за собой ещё и релизный процесс | Высокая | Среднее | Вынести «сборка aar в CI» в отдельную задачу сразу после W0 |
| V-P03 (пул потоков) ломает код, ожидающий «свой» поток | Средняя | Высокое (дефекты в проде) | Отдельный PR, флаг `phantom.pool`, неделя беты |
| Строгая валидация (V-M02, V-B05, V-P05) блокирует «работавшие» конфиги | Высокая | Среднее (UX) | Тексты ошибок указывают правило/профиль; отдельная «починка» не нужна — пользователь правит сам |
| Корпус фикстур D1 разрастается | Средняя | Низкое | Фиксировать только кейсы из отчёта + 2-3 на протокол |
| Go-версия из `go.mod` (1.26) недоступна в CI-образе | Средняя | Низкое | `actions/setup-go` с `go-version-file`, без хардкода |

---

## 6. Определение «готово»

- Все 15 сценариев из `README.md` §5 существуют и зелёные в CI.
- `python3 tools/verify/run_all.py --expect=fixed` — зелёный: группа A (связность плана), группа B (ни одного
  маркера дефекта в коде), группа C (Go-тесты `tools/verify/go`, `cmake`, `protoc`). Это и есть приёмка;
  ручных чек-листов в проекте нет (`DOCUMENTATION/VERIFICATION.md`).
- `ci:clean-build` собирает все три платформы из чистого клона без ручных шагов.
- Ни одна карточка не осталась без теста: у каждой в разделе **Тест** указан файл и условие.
- Спека бандла (`BUNDLE_SPEC_V1.md`) и `LAN_SYNC.md` описывают **то, что делает код**, и проверяются
  `docs-line-refs`.
- Опровергнутые находки (`02-REFUTED-AND-WEAKENED.md`) не «починены» — они и не должны быть.
