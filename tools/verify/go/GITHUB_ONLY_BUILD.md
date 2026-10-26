# Сборка ядра без proxy.golang.org: только GitHub

Проверено 2026-10-26 против `ae04af3`. Задача: выяснить, можно ли собрать `SOURCE_CODE/core/server`
(`ThroneCore`) в среде, где **нет** `proxy.golang.org` и `sum.golang.org`, но есть `github.com`.
Вывод: да, граф зависимостей собирается целиком из github-исходников; сборка доходит до линковки и
упирается в два настоящих дефекта проекта, а не в сеть.

## Как воспроизвести

```sh
# клонировать зеркала и написать go.work
tools/verify/go/github_only_build.sh /tmp/mirror /tmp/work

# полная проверка: сгенерировать gen/, собрать с тегами из документации, прогнать тесты
PATH=/path/to/go1.26/bin:$PATH tools/verify/go/github_only_build.sh /tmp/mirror /tmp/work --test
```

`--test` требует Go **1.26.x** (то, что в `go.mod`): на 1.27 сборка падает на линковке, см. ниже.

Скрипт: 31 модуль клонируется по тегу или по точному коммиту из `go.mod` (все — официальные
github-зеркала: `golang.org/x/*` → `github.com/golang/*`, `google.golang.org/grpc` → `grpc/grpc-go`,
`google.golang.org/protobuf` → `protocolbuffers/protobuf-go`, `go.uber.org/zap` → `uber-go/zap`,
`gvisor.dev/gvisor` → `google/gvisor`, `filippo.io/edwards25519` → `FiloSottile/edwards25519` и т. д.),
плюс `go.work` с `replace` на локальные каталоги. `GOPROXY=off` в конце — доказательство, что сеть
больше не нужна. Замер: **51 с и 394 МБ** на все клоны.

Тонкости, которые стоили времени и записаны в скрипте:

* `GOPROXY=direct` умеет тянуть модуль, только если его домен сам отдаёт `go-get`-метаданные или это
  github; для `golang.org/x/*`, `google.golang.org/*`, `go.uber.org`, `go4.org`, `gvisor.dev`,
  `golang.zx2c4.com`, `zombiezen.com`, `lukechampine.com` он падает с `unrecognized import path`, и
  чинится это только зеркалом + `replace`.
* `GOPROXY=direct` **не** умеет резолвить псевдо-версии, чей коммит не является верхушкой ветки:
  `github.com/sagernet/sing-tun@…d67734281390`, `sagernet/gliderssh@…2194faca5648`,
  `throneproj/xray-core@…735fffaa66af`, `throneproj/wireguard-go@…fa1854fe7880` дают
  `invalid version: unknown revision`. Коммиты при этом существуют (проверено `gh api`), просто
  `git clone` их не приносит — нужен `git fetch origin <full-sha>`, а полный SHA приходится
  резолвить через API. Скрипт делает это сам.
* Часть модулей есть в графе, но не компилируется под linux: `golang.zx2c4.com/wintun`,
  `golang.zx2c4.com/wireguard/windows`, `zombiezen.com/go/capnproto2`, тестовые/observability-зависимости
  `grpc` (`opentelemetry`, `cloud.google.com/go/*`, `gonum`, `cel.dev`). Для них достаточно заглушки с
  одним `go.mod` — и это безопасно: если пакет действительно понадобится, сборка упадёт с `no Go files`,
  а не пройдёт молча. Таких заглушек скрипт создаёт сам, по одной на итерацию сборки.
* Модуль `google.golang.org/genproto/googleapis/{rpc,api}` — **подмодули** одного репозитория
  `googleapis/go-genproto`; `replace` должен указывать на подкаталоги, иначе Go молча берёт корневой
  `go.mod` (`module google.golang.org/genproto`) и в граф влезают сотни `cloud.google.com/go/*`.

## Что получилось (Go 1.26.6)

**A. Репозиторий как есть** — сборка останавливается на первой же строке импорта:

```
dispatch.go:4:2: package ThroneCore/gen is not in std (…/src/ThroneCore/gen)
```

Это V-D01, подтверждённый end-to-end, а не через `go list`: пакета с сгенерированным кодом в дереве нет,
и `ThroneCore` не собирается вообще — ни `go build`, ни `go test`, ни `go vet`.

**B. Тот же код, но `gen/` сгенерирован** (`protoc 35.1` из `grpcio-tools`, `protoc-gen-go v1.36.11`,
`protoc-gen-go-grpc` из `grpc-go v1.82.1`):

```sh
protoc -I gen --go_out=gen --go_opt=paths=source_relative \
            --go-grpc_out=gen --go-grpc_opt=paths=source_relative gen/libcore.proto
```

С **Go 1.26.6** сборка проходит целиком:

```
tags=with_gvisor,with_quic,with_dhcp,with_wireguard,with_shadowsocksr,with_utls
binary /tmp/phantomcore 89908206 bytes
```

Бинарь живой: печатает `sing-box: unknown / Xray-core: 26.7.28`, затем падает на `parent check`
(его запускает GUI, а не терминал) — то есть все 60+ библиотек, включая форки sagernet и xray-core,
собраны из github-исходников, и ни одна не пришла из прокси.

`go test ./...` (Go 1.26.6, те же теги):

```
ok   ThroneCore                 0.9s
ok   ThroneCore/internal/browsercdp
ok   ThroneCore/internal/slot
ok   ThroneCore/internal/xray
ok   ThroneCore/mobile/phantomcore
FAIL ThroneCore/internal/boxdns/winipcfg [setup failed]   <- windows-only, ожидаемо на linux
```

## Две вещи, которые ломают сборку

**1. Тег `with_ech` из документации.** `DOCUMENTATION/BUILD_INSTRUCTIONS.md:19` предлагает
`-tags "…,with_ech,…"`, а в вендоренном sing-box этот тег превращён в принудительную ошибку
(`third_party/sing-box/common/tls`: «the separate `with_ech` build tag has been deprecated…»).
Команда из документации не компилируется вообще. Без `with_ech` — собирается.

**2. Версия Go.** С **1.27.3** всё компилируется, но линковка падает:

```
github.com/sagernet/sing-box/transport/v2rayhttp.ResetTransport:
    relocation target golang.org/x/net/http2.(*Transport).connPool not defined
github.com/xchacha20-poly1305/sing-trusttunnel.forceCloseAllConnections: … same
```

Причина: `third_party/sing-box/transport/v2rayhttp/force_close.go:46` делает `//go:linkname` на
неэкспортированный метод `golang.org/x/net/http2.(*Transport).connPool`, а компилятор 1.27 этот символ
не эмитит (проверено `go tool nm` по архиву пакета — символа нет вовсе). `-ldflags=-checklinkname=0`,
`-gcflags=all=-l` и `-gcflags=golang.org/x/net/http2=-l` **не помогают**. Документация при этом обещает
«Go 1.22+», а `go.mod` просит `go 1.26` без `toolchain`-пина. Отсюда карточка N8.

## Побочная правка `go.mod`

Первый прогон сборки шёл с `GOFLAGS=-mod=mod`, и тулчейн переписал `SOURCE_CODE/core/server/go.mod`: строка
`github.com/miekg/dns v1.1.72` переехала из блока `// indirect` в прямой `require`. Это корректно —
`mobile/phantomcore/dns.go:28` импортирует пакет напрямую, так что пометка `// indirect` была неверной;
версия и `go.sum` не изменились. Правка оставлена в ветке и записана здесь, потому что её сделал
инструмент, а не человек, — при мерже она не должна выглядеть необъяснимой.

## Выводы для плана

1. **V-D01 подтверждён полноценно.** Правка из карточки (закоммитить сгенерированный пакет) —
   необходима и достаточна для сборки: с `gen/` собирается всё, включая тесты. Заодно уточнение:
   при `go_package = "./;gen"` и `paths=source_relative` `protoc-gen-go` выдаёт `package gen`, и он
   **импортируется** как `ThroneCore/gen` — относительный `go_package` сам по себе сборку не ломает;
   отсутствие файлов ломает, а `"./;gen"` стреляет, только когда другой `.proto` импортирует
   `libcore.proto` (измерено отдельно группой C).
2. **N8 (новая карточка):** команда из документации нерабочая (`with_ech`), тулчейн не закреплён
   (`go.mod` без `toolchain`, документация обещает 1.22+), а на 1.27 сборка падает. Всё это лечится
   тремя строками в документации/`go.mod` и CI-джобом, который собирает **той же командой, что в
   документации**.
3. **Группа C может проверять настоящее ядро.** Раньше `run_all.py` проверял только собственный
   `tools/verify/go`; теперь `--test` прогоняет `go test ./...` самого `ThroneCore`, и это уже
   исполняемая проверка, а не ссылка на CI.
