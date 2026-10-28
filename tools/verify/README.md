# tools/verify

Проверки, которые не являются юнит-тестами: связность плана, наличие дефектов в коде, поведение тулчейнов.

```
python3 tools/verify/run_all.py                    # план + дефекты на месте + тулчейны
python3 tools/verify/run_all.py --expect=fixed     # после правок: дефектов быть не должно
python3 tools/verify/run_all.py --only=A|B|C       # одна группа
python3 tools/verify/run_all.py --verbose
```

Группы: **A** — сам план (ссылки `файл:строка`, парность fences, суммы оценок, покрытие ID, пути, отсутствие
ручных чек-листов); **B** — маркеры дефектов в коде (baseline) или их отсутствие (`--expect=fixed`),
а также **маркеры фиксов из `rev/3.md` и `rev/3_V3-fixes.md`** (`FIX_MARKERS`: проверяются в обоих режимах, красная строка
означает откат фикса, а не возврат дефекта; для V2-105 — отдельная проверка `check_winipcfg_tags`,
считающая `//go:build windows` в `internal/boxdns/winipcfg`); **C** — то, что требует настоящего инструментария:
`go test`/`go vet` для `go/`, `cmake`, `protoc` + `protoc-gen-go`, а также компиляция и запуск
plain-тестов (`SOURCE_CODE/pc/tests` без Qt) и проверка bucket-выражения на настоящем SQLite.

Правило и карта сценариев: `DOCUMENTATION/VERIFICATION.md`.

## `db/` — bucket-выражение на настоящем SQLite

`db/bucket_expr_check.py` компилирует g++-харнесс вокруг **репозиторного** `BucketExpr.cpp` (того же
транслята, который встраивают в запросы `TrafficStatsRepo`), печатает построенные выражения и выполняет
их в in-memory SQLite по эпохам, включающим 0, отрицательные значения и точные границы корзин, со
смещениями обеих знаков (от −39600 до +54000). Ожидаемое значение — floor-деление Python. Ловит A3-02
(trunc вместо floor для западных смещений): старое выражение на эпохе 0 при UTC−5 давало 18000 вместо
−68400 — ровно эту пару проверка и сравнивает.

## Plain-тесты (группа C)

`SOURCE_CODE/pc/tests` содержит правила, намеренно написанные без Qt, чтобы они собирались и бегали
там, где есть хотя бы C++-компилятор: `ChainPickerTest`, `SpeedFloorPlanTest`, `LanSyncProtocolTest`,
а с фиксом A3-01/A3-02 — ещё `ServiceVerdictRuleTest` (правило выживания исходов service-check) и
`BucketExprTest` (форма bucket-выражения). `run_all.py` собирает и запускает их g++/clang++ при
наличии; в Qt-сборке ПК они подключены через `tests/CMakeLists.txt`.

## `qt/` — проверки на настоящем QtCore

`qt/link_parse.py` воспроизводит разбор ссылки WireGuard (`wireguard.cpp:11-34`, `:167-199`, `:236-248`)
через `QUrl`, `QUrlQuery` и `QString::toInt` настоящей Qt (PySide6 — тот же QtCore, что линкуется в ПК).
Сам C++ здесь не компилируется: dev-заголовков Qt в среде нет, поэтому пять строк вокруг вызовов
перенесены руками, а все библиотечные вызовы — настоящие.

```
pip install --break-system-packages PySide6-Essentials
python3 tools/verify/qt/link_parse.py            # напечатать измерения
python3 tools/verify/qt/link_parse.py --check     # упасть, когда поведение изменится
```

`--check` фиксирует **текущее (дефектное)** поведение: `reserved=1,2,3` → `[]`, `reserved=0-1-2` → `[1,2]`,
`address=` → `[]`, порт без `:port` → `-1`, а `PrettyDecoded` оставляет `%2B %2F %25 %3A %40`
закодированными. Когда N6/N7 будут исправлены, скрипт начнёт падать — это и есть сигнал обновить его
вместе с карточками.

В `run_all.py` он намеренно не входит: справочный гейт не должен зависеть от колеса на 150 МБ. Три
grep-маркера N6/N7 (группа B) проверяют то же самое по коду и работают без Qt.

## `net/` — проверка WireGuard-endpoint'а там, где открыт UDP

`net/wg_probe.sh` отвечает на вопрос «отвечает ли этот `wg://` endpoint на handshake и проходит ли через него
трафик». Запускать **не здесь**: в этой среде закрыт UDP-выход (измерено: `8.8.8.8:53` отвечает, `1.1.1.1:53`,
`9.9.9.9:53`, `1.1.1.1:853` — нет, а TCP-«подключение» к чему угодно «удаётся» из-за прокси, который
принимает connect и закрывает соединение на первом же байте). Нужен хост с открытым UDP и `wg-quick`
(референсная реализация — никакой самодельной криптографии в вердикте):

```
tools/verify/net/wg_probe.sh '<wg://... | wireguard://...>'                # полный прогон (root)
tools/verify/net/wg_probe.sh '<link>' --conf-only                          # только конфиг, ключи скрыты
tools/verify/net/wg_probe.sh '<link>' --conf-only --show-secret            # конфиг целиком
```

Вердикт — машинные строки `parse: / endpoint: / handshake: yes|no / tunnel: yes|no / warp: on|off`, коды
выхода `0` (handshake + трафик), `2` (нет handshake), `3` (handshake есть, трафика нет), `4` (нет `wg-quick`
или root), `5` (ссылка не разобрана). Это же и есть ответ на «живой ли сервер»: молчание на handshake без
валидных ключей ничего не доказывает — WireGuard по устройству не отвечает незнакомым ключам, поэтому
вердикт ставится по `latest-handshakes` + `cdn-cgi/trace` (`warp=on`), а не по «есть ли ответ на пакет».

## `go/github_only_build.sh` — сборка ядра без `proxy.golang.org`

Воспроизводит граф зависимостей `ThroneCore` из github-исходников (31 зеркало + заглушки для
Windows-only и тестовых модулей) и пишет `go.work` с `replace`, после чего собирает с `GOPROXY=off`.

```sh
tools/verify/go/github_only_build.sh /tmp/mirror /tmp/work          # зеркала + go.work
GOWORK=/tmp/work/go.work GOPROXY=off GOSUMDB=off GOTOOLCHAIN=local \
    go build ./...                                                 # в SOURCE_CODE/core/server
```

Что этим измерено (`tools/verify/go/GITHUB_ONLY_BUILD.md`): репозиторий как есть не собирается —
`package ThroneCore/gen is not in std` (V-D01); с сгенерированным `gen/` компилируется всё, а линковка
падает на `//go:linkname` в `third_party/sing-box/transport/v2rayhttp/force_close.go:46`.

Режим `--test` дополнительно генерирует `gen/`, собирает ядро с тегами из
`DOCUMENTATION/BUILD_INSTRUCTIONS.md` (без устаревшего `with_ech`) и прогоняет `go test ./...` самого
`ThroneCore`. Требуется Go **1.26.x**: на 1.27 линковка падает на `//go:linkname` (карточка N8).

## `qt/link_parse.cpp` — тот же разбор, но настоящим C++ по настоящим заголовкам Qt

`qt/link_parse.py` проверяет семантику QtCore на реальной библиотеке, но переносит пять строк вокруг
вызовов на Python. `qt/link_parse.cpp` — те же строки **дословно из `wireguard.cpp`** (`Peer::ParseFromLink`
`:11-34`, `wireguard::ParseFromLink` `:167-199`, `ExportToLink` `:236-248`), скомпилированные g++ против
заголовков Qt 6.12, собранных из исходников.

Как получить Qt (в этой среде — только из GitHub, ~5 минут на 2 ядрах):

```sh
git clone --depth 1 --branch v6.12.0 https://github.com/qt/qtbase /tmp/qtsrc
cmake -S /tmp/qtsrc -B /tmp/qtbuild -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=/tmp/qt6 -DQT_BUILD_SUBMODULES=Core \
      -DQT_BUILD_TESTS=OFF -DQT_BUILD_EXAMPLES=OFF \
      -DFEATURE_gui=OFF -DFEATURE_opengl=OFF -DFEATURE_vulkan=OFF \
      -DFEATURE_icu=OFF -DFEATURE_glib=OFF -DFEATURE_dbus=OFF -DFEATURE_zstd=OFF \
      -DFEATURE_system_pcre2=OFF -DFEATURE_system_zlib=OFF -DFEATURE_system_doubleconversion=OFF
cmake --build /tmp/qtbuild --parallel 2 && cmake --install /tmp/qtbuild
```

Затем собрать и запустить харнесс (команда — в шапке файла). Вывод на Qt 6.12.0 (2026-10-26):
round-trip экспорта ПК проходит (`key_ok=1 pub_ok=1`), `reserved=1,2,3` → `[]`, `reserved=0-1-2` → `[1,2]`,
`address=` → игнорируется, порт без `:port` → `-1`, `PrettyDecoded` даёт 42-символьный мусор вместо ключа.
