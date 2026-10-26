# 04. Как проверялось, что запускалось, чего проверить нельзя

## 1. Среда

| Инструмент | Наличие | Следствие |
|---|---|---|
| `git`, `gh` | есть | чтение всех `arena/*` веток |
| `python3` 3.11.2 | есть | запуск grade-B воспроизведений ветки `a8320772` |
| `g++` 12.2 (C++20) | есть | компиляция и запуск существующих Qt-free тестов ПК + фузза PC-парсера |
| Go | **нет** | `go build`/`go test` не запускались; Go-находки подтверждены трассировкой |
| JDK / Kotlin / Gradle / Android SDK | **нет** | мобильные находки — трассировка + JVM-порты из `repro_parsers.py`/`repro_logic_models.py` |
| CMake / Qt 6 / MSVC | **нет** | сборка ПК не запускалась; проверялись CMake-файлы и пути |
| `git-lfs` | нет | LFS-объекты не скачивались; проверялись сами указатели (`stat`, `head`) |

## 2. Что выполнялось

```bash
# 1. Ветки и их содержимое
git fetch origin 'refs/heads/arena/*:refs/remotes/origin/arena/*'
for b in a8320772 6ed9e1af 82d41923 2747cb73; do
  git archive origin/arena/$b-phantom | tar -x -C /tmp/rev/$b
done

# 2. Воспроизведения и тесты ветки a8320772 (единственной, которая их приложила)
cd /tmp/rev/a8320772 && bash CODE_REVIEW_2026-10-24/repro/run_all.sh
```

Фактический итог прогона (сокращённо):

```
=== 1/4 Парсеры ПК -> телефон ===
BUG REPRODUCED: X01 VMess URL vs base64; X02 wg://; X03 local_address/reserved '-';
X04 obfs-password без obfs; X05 :20000-30000; X06 plugin/uot; X07 TUIC/Hy2 поля;
X08 security=false; X09 insecure=1; X10 reserved-нули
Воспроизведено: 10/10; не воспроизведено: нет
=== 2/4 Логические модели ===
BUG REPRODUCED: S03 (StringIndexOutOfBounds на Content-Length: -5);
C02 (свипер удалил поколение, в которое смотрит слот); C01 (сирота extra-процесса)
=== 3/4 Существующие Qt-free тесты ===
LanSyncProtocolTest / ChainPickerTest / SpeedFloorPlanTest: all checks passed
=== 4/4 PC-парсер LAN на враждебных Content-Length ===
-5 / +5 / 5x / 1e26 / 4294967295 -> ok=1 (ответ), request -> malformed content length
5 -> ok=1 bodySize=5, 16777217 -> ok=1 (ответ)   ← валидная длина соблюдается
done — no crash, no hang
```

Три существующих теста **проходят** — это базовая линия: дефекты в них не покрыты, но и не сломаны.

## 3. Что проверялось чтением кода (не по отчётам)

Для каждого пункта `01-CONFIRMED.md` открывался первоисточник и прослеживалась цепочка «вход → ветка → эффект». Ключевые трассы:

- **Мобильная маршрутизация:** `AppPickerScreen.kt` → `RouteViewModel.kt` (`buildRule`, `save`) → `Rules.kt` → `ConfigGenerator.kt` → `AndroidPlatform.kt` → `tun.go`; плюс `rule_abstract.go` (`Match` на пустом `allItems`).
- **Старт/перезапуск ядра:** `CoreController.kt` (`startLocked`, `restartLocked`, `swapProbe`) → `PhantomRuntime.kt` (`generateInput`, `ruleSets`) → `RuleSetManager.kt` (`ensure`, `refreshAll`, `downloadLocked`) → `RuleSetCatalog.kt`.
- **LAN:** `LanSyncProtocol.{cpp,kt}` целиком (фрейминг, `Content-Length`, авторизация) → `LanSyncService.{cpp,kt}` (маяк, таймауты, обработчик `POST /v1/bundle`, клиентский `request`) → `SyncViewModel.kt` → `BundleImporter.kt`; на ПК — `mainwindow_sync.cpp`, `BundleImporter.cpp`.
- **БД ПК:** `Database.h/.cpp` (`exec0/query0/exec`, `openReaders`, `maybeCheckpoint`, `checkpointWal`, `maybeVacuum`), `DatabaseManager.cpp`, `ProfilesRepo.cpp`, `RoutesRepo.cpp`, `GroupsRepo.cpp`, `BlacklistRepo.cpp`, `SettingsRepo` (мьютексов нет), `runOnNewThread` в `Utils.cpp`.
- **UI ПК:** `TestRunner.cpp` (`ResultPoller`, `ResultSink`, `makeSink`) — вызовы `UpdateDataView`/`addTestProgress` из потока поллера.
- **Подписки ПК:** `GroupUpdater.cpp` (`Update`, `sub_clear`, diff, `AddProfileBatch`).
- **Ядро Go:** `dispatch.go`, `server.go` (`Start`/`Stop`), `server_swap.go` (`planSwap`, `sweepOrphanGenerations`), `internal/xray/gate.go`, `internal/slot/slot.go`, `test_utils/common.go`, `main.go` (watchdog), `mobile/phantomcore/{probe,swap,tun}.go`.
- **Ссылки:** `pc/src/configs/outbounds/{vmess,wireguard,hysteria,shadowsocks,tuic}.cpp`, `common/{TLS,utils}.cpp`, `sub/GroupUpdater.cpp` (диспетчер схем); `mob/config/.../parse/*.kt`, `gen/{Outbounds,Dns,Rules,XrayBridge,ConfigGenerator}.kt`, `model/ServerSpec.kt`.
- **Сборка/дистрибуция:** `core/.gitignore`, `core/server/gen/`, `server/go.mod`, `pc/cmake/myproto.cmake`, `mobile/core/build.gradle.kts`, `mobile/app/build.gradle.kts`, `mobile/app/libs/`, `.gitattributes`, `stat`/`head` по бинарникам, `README.md`, `DOCUMENTATION/BUILD_INSTRUCTIONS.md`, `AGENTS.md`.

## 4. Новое: чего не было ни в одной ветке

| ID | Находка | Тяжесть | Доказательство |
|---|---|---|---|
| **N1** | `CoreController.startLocked` (и `restart`, и `switchTo`) выполняется **под общим `lock`**, а внутри — последовательное скачивание rule-set'ов: `RuleSetManager.ensure` идёт по списку в цикле, у клиента `callTimeout(60 s)`. Старт VPN без сети с 4–6 rule-set'ами держит блокировку до нескольких минут; `stop()`/`restart()` из UI в это время ждут, отменить загрузку нельзя | M | `CoreController.kt:67,72,104` (все три под `lock`), `:128-150`; `PhantomRuntime.kt:85`; `RuleSetManager.kt:31-52,37-38` (`direct.newBuilder().callTimeout(60, …)`) |
| **N2** | `LanSyncProtocol.parseResponse` (телефон) не проверяет `MAX_BODY_BYTES`, в отличие от `parseRequest` (`:157`): парсер сам по себе принимает заявленную длину вплоть до `Int.MAX`; сейчас спасает только `readBytesLimited` в вызывающем коде | L | `LanSyncProtocol.kt:243-262` vs `:153-163`; `LanSyncService.kt:395-406` |
| **N3** | `GenerateInput.bridgeSecret` имеет рабочий дефолт `"phantom"` (`ConfigGenerator.kt:28`), а `probeFor` зашивает его явно (`:116`); продовый `generate()` всегда передаёт случайный, но дефолт остаётся готовым источником предсказуемых loopback-кредов для любого нового вызывающего | L | `ConfigGenerator.kt:19-30,110-120`; `XrayBridge.kt:26-43` |
| **N4** | `RoutesRepo::UpdateRouteProfiles` читает `SELECT id FROM route_profiles` **до** взятия `RoutesRepo::mutex` (мьютекс берётся ниже) — ещё один путь, где к соединению обращаются вне сериализации; усиливает V-P01 | L | `RoutesRepo.cpp:517-527` |
| **N5** | `ConfigGeneratorTest` не покрывает `AppsMode.ONLY` со списком, содержащим только собственный пакет, — поэтому V-M01 проходит тесты. Готовый regression case | L (тестовый пробел) | `config/src/test/.../ConfigGeneratorTest.kt:33-56` (`ownPackageAlwaysExcluded` :33, `onlyModeUsesIncludePackage` :37, `onlyModeWithNoApps…` :51) |

## 5. Что подтвердить нельзя без рантайма (честные границы)

| Вопрос | Почему |
|---|---|
| Реальный захват трафика при V-M01 | нужен Android-эмулятор/устройство и `VpnService.Builder` |
| Поведение Android 14+ foreground service (`2747cb73` MP-2) | нужен рантайм; в коде нарушений не видно |
| «Сервер с `spx`/ALPN перестанет подключаться» (REV-04) | подтверждена только **потеря полей** в JSON; отказ конкретного сервера не проверялся |
| Воспроизведение гонки SQLite (V-P01) | нужен Qt-билд + нагрузка (`go`/`cmake` недоступны) |
| `unknown transport type: splithttp` на старте ядра (V-M04) | следует из enum sing-box, но запуск ядра не выполнялся |
| Квадратичный перепарс LAN на ПК (V-L11) | оценка по коду `readyRead`-обработчика, замер не проводился |
| `NoSuchMethodError` на API < 33 (`2747cb73` MP-3) | сейчас закрыт строковой перегрузкой `decode`; регрессия возможна, но не воспроизводима без устройства |
| Полная сборка любого из трёх компонентов | нет Go/JDK/Android SDK/Qt/CMake — все build-находки статические (отсутствующие файлы и шаги), что для «не собирается с чистого клона» достаточно |

## 6. Предлагаемый минимальный набор regression-тестов (по подтверждённым дефектам)

1. **Per-app:** `ONLY` со списком `[ownPackage]`, `ONLY` со смешанным списком, `ONLY` без приложений — проверять итоговое решение `VpnService.Builder` (allow vs deny), а не только JSON (V-M01).
2. **Порты правил:** `""`, `0`, `65536`, `99999999999999999999`, `abc` — правило без matchers не должно появляться (V-M02).
3. **Rule-set:** файл уже на диске + нет сети → правило остаётся в конфиге; URL-значение `ruleSet` → `type:"remote"` (V-M03).
4. **LAN-фрейминг, матрица:** absent / valid / nonnumeric / negative / overflow / above-limit / truncated `Content-Length` — на обеих сторонах, для request **и** response (V-L01, V-L02, V-L10).
5. **LAN-приём:** статус и тело ответа должны отражать результат применения пакета; отправитель не должен показывать успех при отказе (V-L03).
6. **Round-trip ссылок ПК→телефон и телефон→ПК** по фикстурам: vmess URL-форма, `wg://`/`wireguard://`, reserved с нулями, hy2 obfs/hopping, ss plugin/uot, tuic/hy2 поля, `security`/`insecure` (V-X01…X09). Заготовка — `repro_parsers.py`.
7. **Бандл:** правило на несуществующий `server:` → пропуск + warning; `active` без подтверждения не меняет маршрут; `version: 0`, `action: "garbage"`, правило `{}` (V-B01…V05, V-L04).
8. **Core:** `Start` с битым Xray и extra-процессом — потомка нет; swap без `retire_generation` + слот в старое поколение — свипер не трогает (V-C01, V-C02).
9. **ПК:** `SaveTraffic`/`SaveTrafficBatch`/`RoutesRepo` одновременно под нагрузкой — нет `cannot start a transaction within a transaction` (V-P01); `checkpointWal` возвращает false при `busy=1` (V-P02).
10. **TestRunner:** ни один вызов виджетов/`dataViewHtmlGenerator_` не идёт из потока поллера (V-P04).
11. **Подписка ПК:** `200 OK` + HTML / пустое тело при `sub_clear` on и off → состав группы не меняется (V-P05).
12. **CI:** `gradlew` с executable-битом (`100644` сейчас — REV-08), наличие `gen/*.pb.go` и `phantomcore.aar`, `git lfs pull` в инструкции (V-D01, V-D02, V-D06, V-D05).

## 7. Итог по веткам

- `82d41923` — самая высокая плотность подтверждённых находок на объём (8/8), и три из них (REV-01/02/03) не нашла ни одна другая ветка. Механизмы описаны корректно.
- `6ed9e1af` — 15/15 подтверждено, хорошие PC/CORE/LAN-разрезы; тяжести местами завышены (PC-1, CORE-1), но факты верны.
- `a8320772` — самый большой охват (41 находка, 40 подтверждено) и единственная ветка с воспроизведениями; одна находка опровергнута (S04), у одной неверен механизм (S06), одно утверждение в `06-reverification` переоценено в сторону «не баг». Нумерация X03/X10 расходится между реестром и скриптом.
- `2747cb73` — в основном пересказ старых `AUDIT_REPORTS` без новой проверки: 17 подтверждено, 6 опровергнуто, 3 «не баг», 7 частично/недоказуемо; из 7 собственных опровержений 5 верны, 1 частично, 1 неверно; `geoip.md` из оглавления отсутствует. Полезные уникальные пункты: потокобезопасность UI в `TestRunner`, `directDomainsRuleSetPath`, синхронный DNS в zapret, `clash`-парсер.
