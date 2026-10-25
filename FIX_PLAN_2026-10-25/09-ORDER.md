# I. Порядок работ, приёмка и трудозатраты

## 1. Граф зависимостей

```
W0 (сборка)  ──►  W1 (данные/приватность)  ──►  W2 (интероп)  ──►  W3 (LAN)
                        │                                            ▲
                        ├──►  W4 (ПК-гигиена)  ────────────────────┘
                        ├──►  W5 (ядро Go)
                        └──►  W6 (бандл/доки)
```

Жёсткие зависимости (нельзя менять порядок):

| Блокирующее | Блокируемое | Почему |
|---|---|---|
| W0 целиком | всё остальное | без `*.pb.go` и `*.aar` ничего не собирается и не проверяется |
| V-P01 | V-P03, V-P14, N4 | все три используют `Database::Transaction` |
| V-M02 (`RuleSpec.hasSelector`) | V-B05 | одна функция валидации правила |
| V-M03 (`RuleSetResolution`) | N1, V-M05 | тип зависимости `CoreController` меняется один раз |
| V-L03 (`BundleApplyResult`) | V-L05 | диалог подтверждения возвращает результат приёмнику; **обе карточки — в W1**, порядок внутри волны обязателен |
| Корпус `testdata/links` | V-X01…X09, V-B02 | фикстуры — общий контракт обеих сторон |
| V-M01 | N5 | тест пишется вместе с исправлением |

---

## 2. Последовательность коммитов

Порядок — это и есть рекомендуемая история PR (один PR на волну; внутри — коммиты по строкам таблицы).

### W0 — «собирается из чистого клона» (7 коммитов)

1. `build(core): generate and commit libcore.pb.go` — V-D01 (+ удаление `*.json` из `.gitignore`)
2. `build(pc): point myproto.cmake at the sibling core tree` — V-D04
3. `build(mobile): commit phantomcore.aar via LFS + checksum` — V-D02
4. `build(mobile): version from version.properties, release signing from env` — V-D05
5. `build(mobile): export Room schema 2` — V-M07
6. `docs(build): Go 1.26, LFS, proto and aar steps` — V-D03, V-D06
7. `ci: clean-build, proto-up-to-date, aar-verify, no-lfs-pointers` — новые джобы

**Гейт W0:** четыре команды из `07-BUILD-DOCS.md` выполняются на чистой машине; CI зелёный.

### W1 — «не терять данные и не сливать трафик» (18 коммитов)

8. `fix(db): single writer per connection (Database::Transaction)` — V-P01
9. `fix(db): read route ids under the same lock` — N4
10. `fix(db): profile + membership in one transaction` — V-P14
11. `test(db): concurrency and checkpoint regression` — тесты R8
12. `fix(ui): test pollers marshal UI updates to the UI thread` — V-P04
13. `fix(sub): never clear a group on an empty parse` — V-P05
14. `fix(mobile): ONLY mode must not invert into deny-all` — V-M01 + N5
15. `fix(mobile): reject rules without selectors and invalid ports` — V-M02
16. `fix(mobile): resolve rule-sets from cache, abort start when missing` — V-M03
17. `fix(mobile): don't hold the controller lock across downloads` — N1
18. `fix(mobile): restart the core when the active profile is edited` — V-M05
19. `fix(mobile): require an explicit bridge secret` — N3
20. `fix(bundle): never rewrite an unknown server key to proxy` — V-B01
21. `fix(bundle): reject version 0 and selector-less rules` — V-B05
22. `fix(sync): propagate the apply result to the sender (BundleApplyResult)` — V-L03
23. `fix(sync-pc): apply bundle's active route only when the user hasn't chosen` — V-L04
24. `fix(sync-mobile): confirm a bundle before applying it` — V-L05
25. `fix(sync): throttle pairing attempts per source, stop the service with the dialog` — V-L06

**Гейт W1:** R3–R8, R10, R11, R13–R15 из `README.md` §5 зелёные; ручной сценарий «VPN включается/выключается
во время загрузки rule-set» укладывается в 1 с.

### W2 — «ссылки ходят в обе стороны» (13 коммитов)

26. `test(interop): shared link corpus and both-side test harness` — инфраструктура D1
27. `fix(pc,mobile): VMess in v2rayN form + legacy import` — V-X01
28. `fix(pc,mobile): canonical WireGuard link` — V-X02
29. `fix(pc): keep zeros in reserved` — V-X03
30. `fix(pc): export hysteria2 obfs type` — V-X04
31. `fix(pc,mobile): hysteria2 port range in mport` — V-X05
32. `fix(mobile): shadowsocks plugin/uot` — V-X06
33. `fix(mobile): tuic/hysteria2 extra fields and TLS flags` — V-X07
34. `fix(pc): explicit TLS security parsing` — V-X08, V-X09
35. `fix(mobile): normalise splithttp, reject unknown transports` — V-M04
36. `fix(mobile): xray bridge keeps spiderX and alpn; vless encryption` — V-M06, V-M09
37. `fix(mobile): DNS server parsing` — V-M08 (+ V-M11 диагностика парсеров)
38. `fix(pc): export only linkable profiles to a mobile bundle` — V-B02

**Гейт W2:** R1, R2 зелёные; `DOCUMENTATION/LINK_FORMATS.md` существует и соответствует корпусу.

### W3 — «LAN-протокол не падает от чужого байта» (5 коммитов)

39. `fix(sync-mobile): bound and validate Content-Length` — V-L01, N2
40. `fix(sync-pc): treat a malformed length as an error` — V-L02
41. `fix(sync): unify the idle timeout at 15 s` — V-L07
42. `fix(sync-pc): broadcast on every interface; 413 for oversized requests` — V-L08, V-L10
43. `fix(sync-mobile,pc): hello without a code; incremental request parsing` — V-L09, V-L11

**Гейт W3:** R9 зелёный; фаззинг `lan_pc_fuzz.cpp` (из отчёта) и его Kotlin-аналог 10 минут без исключений.

### W4 — «ПК: обновления и потоки» (5 коммитов)

44. `fix(db): honour the WAL checkpoint result` — V-P02
45. `refactor(threads): event-loop worker pool instead of a thread per call` — V-P03
46. `fix(update): own release repo + digest verification` — V-P06
47. `fix(geo): verify downloaded geo assets` — V-P07, V-P08
48. `fix(pc): no shell string building; base path; async DNS; strict parsers` — V-P09…V-P13

### W5 — «ядро» (4 коммита)

49. `fix(core): clean up extra process and xray on a failed start` — V-C01, V-C05
50. `fix(core): sweep must not retire a generation a slot points at` — V-C02
51. `fix(core): bound dispatch payload, inflight and context` — V-C04
52. `fix(core): gate retries; test utils keyed by index` — V-C03, V-C06

### W6 — «бандл и документация» (4 коммита)

53. `fix(bundle): keep identity binding; allow disabling auto-update` — V-B03, V-B04
54. `fix(sub): retry via proxy on 403/451; keep url params before the fragment` — V-M10
55. `docs(mobile): WireGuard limitation is visible at import` — V-M12
56. `docs: AGENTS paths, AUDIT_REPORTS corrections, line-ref CI` — V-D07, V-D08

---

## 3. Критерии приёмки по волнам

| Волна | Автоматическая приёмка | Ручная приёмка |
|---|---|---|
| W0 | `ci:clean-build`, `ci:proto-up-to-date`, `ci:aar-verify`, `ci:no-lfs-pointers` | клон на чистую машину, 4 команды |
| W1 | R3–R8, R10, R11, R13–R15 | «только PHANTOM» не заворачивает весь трафик; выключение VPN во время загрузки rule-set; пакет по LAN требует подтверждения; 10 неверных кодов → блокировка |
| W2 | R1, R2 + `interop` джоб (оба языка) | 3 реальные подписки ПК → телефон и обратно |
| W3 | R9, `LanSyncProtocolTest` ×2 языка, фаззинг 10 мин | синхронизация по Wi-Fi с телефоном и ПК |
| W4 | `DownloadVerifyTest`, `GeoAssetValidateTest`, `WorkerPoolTest`, `DatabaseCheckpointTest` | обновление с проверкой хэша; скачивание geo; импорт 5k профилей |
| W5 | R12 + `go test ./...` (включая новые `dispatch_test.go`, `server_test.go`, `server_swap_test.go`) | hot swap 10 раз подряд без разрыва |
| W6 | `BundleCodecTest`, `BundleImporterTest`, `docs-paths` | импорт файла бандла, экспорт, LAN-обмен |

---

## 4. Сводная таблица (65 записей отчёта + 5 новых находок; V-P15 — дубль, показан для полноты)

| ID | Тяжесть | Волна | Оценка |
|---|---|---|---|
| V-X01 | H | W2 | M |
| V-X02 | H | W2 | M |
| V-X03 | M | W2 | S |
| V-X04 | M | W2 | S |
| V-X05 | M | W2 | M |
| V-X06 | M | W2 | M |
| V-X07 | M | W2 | M |
| V-X08 | L | W2 | S |
| V-X09 | L | W2 | S |
| V-L01 | M/H | W3 | S |
| V-L02 | M | W3 | S |
| V-L03 | M | W1 | M |
| V-L04 | M/H | W1 | S |
| V-L05 | M/H | W1 | M |
| V-L06 | M | W1 | M |
| V-L07 | L | W3 | S |
| V-L08 | L | W3 | S |
| V-L09 | L | W3 | S |
| V-L10 | L | W3 | S |
| V-L11 | L | W3 | M |
| V-P01 | M | W1 | L |
| V-P02 | L | W4 | S |
| V-P03 | L/M | W4 | M |
| V-P04 | H | W1 | M |
| V-P05 | H/M | W1 | M |
| V-P06 | M | W4 | M |
| V-P07 | M | W4 | M |
| V-P08 | L | W4 | S |
| V-P09 | L | W4 | S |
| V-P10 | L | W4 | S |
| V-P11 | L | W4 | S |
| V-P12 | L | W4 | S |
| V-P13 | L | W4 | S |
| V-P14 | L | W1 | M |
| V-P15 | — | — | дубль V-P04 |
| V-M01 | H | W1 | M |
| V-M02 | H | W1 | M |
| V-M03 | H | W1 | L |
| V-M04 | H/M | W2 | M |
| V-M05 | M | W1 | M |
| V-M06 | M/L | W2 | S |
| V-M07 | L | W0 | S |
| V-M08 | L | W2 | M |
| V-M09 | L | W2 | S |
| V-M10 | L | W6 | S |
| V-M11 | L | W2 | S |
| V-M12 | L (не дефект) | W6 | S |
| V-B01 | M | W1 | S |
| V-B02 | M | W2 | S |
| V-B03 | L | W6 | S |
| V-B04 | L | W6 | S |
| V-B05 | L | W1 | M |
| V-C01 | M | W5 | S |
| V-C02 | M | W5 | M |
| V-C03 | L | W5 | M |
| V-C04 | L | W5 | M |
| V-C05 | L | W5 | S |
| V-C06 | L | W5 | S |
| V-D01 | H (build) | W0 | M |
| V-D02 | H (build) | W0 | M |
| V-D03 | L | W0 | S |
| V-D04 | M (build) | W0 | S |
| V-D05 | L | W0 | M |
| V-D06 | M | W0 | S |
| V-D07 | L | W6 | S |
| V-D08 | L (info) | W6 | S |
| N1 | M | W1 | M |
| N2 | M | W3 | S |
| N3 | M | W1 | S |
| N4 | L | W1 | S |
| N5 | L (покрытие) | W1 | S |

## 5. Трудозатраты

Пересчитано по карточкам (после переноса V-L03 в W1 и добавления D7): сумма по карточкам совпадает с суммой
по волнам.

| Волна | Оценка, инженеро-дней | Что внутри |
|---|---|---|
| W0 | **8** | 7 карточек сборки + Room-схема, включая CI |
| W1 | **31,5** | 18 карточек: V-P01 (4) — самая тяжёлая; V-M03 (3); V-L03/V-L05 вместе (3,5); V-L06 с блокировкой по источнику (1,5); D7 — разбор новых строк по ресурсам (1); R13–R15 (0,5) |
| W2 | **18** | 15 карточек, включая корпус фикстур (2) и двусторонний harness (1) |
| W3 | **5,5** | 8 карточек, включая фаззинг обеих реализаций |
| W4 | **9,5** | 10 карточек ПК |
| W5 | **7,5** | 6 карточек ядра |
| W6 | **3** | 6 карточек (бандл, подписки, документы) |
| **Итого** | **83** | один инженер — ~4 месяца; двое — ~10–11 недель до конца W2 |

С двумя инженерами (один ведёт ПК+ядро, второй — телефон+LAN) критический путь `W0 → W1 → W2` ≈
**10–11 недель**; W3–W6 идут параллельно, начиная с W1.

## 6. Что считать «планом выполненным»

- Все 15 регрессионных тестов из `README.md` §5 существуют и зелёные в CI, каждый — в своей волне.
- `ci:clean-build` собирает все три платформы из чистого клона без ручных шагов.
- Ни один пункт из `../REVIEW_VERIFICATION_2026-10-25/01-CONFIRMED.md` не остался без commit-ссылки.
- `DOCUMENTATION/LINK_FORMATS.md`, `LAN_SYNC.md`, `BUILD_INSTRUCTIONS.md`, спека бандла описывают **то, что
  делает код**, и проверяются `docs-line-refs`/`interop` джобами.
- Опровергнутые находки (`02-REFUTED-AND-WEAKENED.md`) не «починены» — они и не должны быть.
- Ни одна новая пользовательская строка не введена литералом (D7); ни один новый `.cpp/.h` не забыт в
  `pc/CMakeLists.txt` (D8) — проверяется грепом в `ci:docs-paths`.
