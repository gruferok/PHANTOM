# 00. Метод, объём и ограничения среды

## Задача

Ревью всего репозитория `gruferok/PHANTOM` на коммите `ae04af3` (2026-10-24):
найти и **подтвердить** реальные баги, ничего не исправляя; оформить документацию
для параллельного агента, который будет чинить.

## Что есть что в репозитории

| Часть | Путь | Стек |
|---|---|---|
| Ядро | `SOURCE_CODE/core/server` | Go 1.26, форк sing-box (`core/third_party/sing-box`), Xray, protobuf-IPC с GUI |
| Телефон | `SOURCE_CODE/mobile` | Kotlin, 9 модулей, ядро тем же Go-кодом через gomobile (`mobile/phantomcore`) |
| ПК | `SOURCE_CODE/pc` | C++20/Qt6, SQLite (SQLiteCpp), форк Throne |
| Документация/знания | `DOCUMENTATION/`, `KNOWLEDGE_AND_MEMORY/` | включая 10 прежних аудитов |

Своего кода ≈101k строк (Go+Kotlin+C++) без вендоренного sing-box.

## Ограничения среды ревью (важно для grade)

В песочнице **нет** Go, JDK/Kotlin, Gradle, CMake, Qt. Скачать Go нельзя
(github releases редиректят на заблокированный `release-assets.githubusercontent.com`;
apt недоступен). Есть: Python 3.11, gcc/g++ 12.2, node. Поставляемые `.exe/.apk/.dat` —
Git LFS-пойнтеры (133 байта), `git-lfs` не установлен — бинари не исследовались.

Отсюда шкала достоверности каждой находки в `BUGS.md`:

- **Grade A** — настоящий код скомпилирован и выполнен (g++ для Qt-free C++).
- **Grade B** — построчный порт чистой логики на Python + выполнение портированных
  кейсов (`repro/*.py`). Порты сверены с исходниками обеих сторон дословно;
  расхождение порта с оригиналом возможно, поэтому перед фиксом — нативный тест.
- **Grade C** — статическая трассировка пути вызова по исходникам с точными
  `файл:строка` и явной цепочкой «вход → ветка → эффект». Принималась только при
  полностью прослеживаемой цепочке без догадок о поведении библиотек; где поведение
  библиотеки существенно (Qt, sing-box, SQLite), это оговорено в тексте находки.

## Что реально выполнено (grade-A прогоны)

```
g++ -std=c++20 -Wall -Wextra -ISOURCE_CODE/pc
  tests/LanSyncProtocolTest.cpp  src/sync/LanSyncProtocol.cpp      -> all checks passed
  tests/ChainPickerTest.cpp      src/testing/ChainPicker.cpp       -> all checks passed
  tests/SpeedFloorPlanTest.cpp   src/testing/pipeline/SpeedFloorPlan.cpp -> all checks passed
  repro/lan_pc_fuzz.cpp          src/sync/LanSyncProtocol.cpp      -> PC-парсер не падает
       на Content-Length: -5 / +5 / 5x / 10^26; ParseResponse на ПК Content-Length
       игнорирует полностью (EOF-фрейминг) — см. BUG-S06.
python3 repro/repro_parsers.py        -> 10/10 расхождений ПК<->телефон воспроизведены
python3 repro/repro_logic_models.py   -> 3/3 модели (LAN-краш, swap, extraProcess)
```

Единая точка входа: `bash CODE_REVIEW_2026-10-24/repro/run_all.sh`.

## Покрытие

Прочитано полностью или по существу:

- **Go-ядро**: `main.go`, `dispatch.go`, `server.go`, `server_swap.go`, `egress.go`,
  `ipc/`, `parentcheck/`, `internal/slot`, `internal/xray/gate.go`, `internal/process`,
  `internal/browsercdp`, `test_utils/`, `mobile/phantomcore/{api,swap,probe}.go`.
- **Телефон**: все парсеры ссылок и `LinkParser`, генераторы (`Outbounds/Dns/Rules/
  XrayBridge/ConfigGenerator`), бандл (`BundleCodec/BundleImporter`), LAN
  (`LanSyncProtocol/LanSyncService/SyncViewModel`), подписки
  (`SubscriptionFetcher/Updater/Merger`, `IdentityResolver`), `DesktopRouteFormat`,
  манифесты, gradle-конфиги.
- **ПК**: экспортёры/парсеры аутбаундов (vmess, wireguard, hysteria, shadowsocks, tuic,
  TLS), `MobileBundle`/`BundleImporter`, LAN (`LanSyncProtocol/Service`,
  `mainwindow_sync`), БД (`Database`, `ProfilesRepo` по ключевым путям),
  `GroupUpdater::Update`, `HTTPRequestHelper`, автообновление, `LinuxCap/MacOS`.
- **Документы**: `BUNDLE_SPEC_V1`, `LAN_SYNC`, `BUILD_INSTRUCTIONS`, фикстура бандла,
  все 10 прежних аудитов (перепроверка — `06-reverification.md`).

Не покрыто глубоко (честно): вендоренный sing-box (кроме точек интеграции), UI-код ПК
помимо затронутых путей, `generate.cpp` целиком (2881 строка — читались мосты, слоты и
точки, на которые ссылаются находки), авторежим телефона (`auto/`) в деталях, тесты
Kotlin/Go не запускались (нет тулчейнов) — только читались при необходимости.

Semgrep был установлен, но наборы правил тянутся с semgrep.dev (сеть ограничена
github/pypi/npm) — вместо него использовались целевые grep-аудиты (exec/system,
panic/`!!`, TODO, небезопасный TLS, секреты). Реальных секретов в коде не найдено;
найденные совпадения — тестовые/фикстурные.

## Принципы отбора находок

- В реестр попало только то, что подтверждено одним из grade выше. Подозрения без
  полной цепочки в реестр не вносились (пара таких мест упомянута в профильных
  документах как «стоит посмотреть», без ID).
- Тяжесть: **High** — функция не работает / чужая конфигурация применяется без воли
  владельца / сборка невозможна. **Medium** — тихая потеря данных или параметров,
  краш по внешнему входу, утечка ресурса. **Low** — расхождение в редких входах,
  робастность, гигиена.
- Осознанные проектные решения (даже спорные) багами не называются, если они
  задокументированы в коде и согласованы между сторонами; расхождение «комментарий
  обещает — код делает наоборот» считается багом (BUG-S01).
