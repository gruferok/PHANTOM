# Сборка ядра без proxy.golang.org: только GitHub

Проверено 2026-10-26 против `ae04af3`. Задача: выяснить, можно ли собрать `SOURCE_CODE/core/server`
(`ThroneCore`) в среде, где **нет** `proxy.golang.org` и `sum.golang.org`, но есть `github.com`.
Вывод: да, граф зависимостей собирается целиком из github-исходников; сборка доходит до линковки и
упирается в два настоящих дефекта проекта, а не в сеть.

## Как воспроизвести

```sh
tools/verify/go/github_only_build.sh /tmp/mirror /tmp/work        # клонировать зеркала + go.work
cd SOURCE_CODE/core/server
GOWORK=/tmp/work/go.work GOPROXY=off GOSUMDB=off GOTOOLCHAIN=local go build .
```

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

## Что получилось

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

Все пакеты `ThroneCore` **компилируются**. Линковка падает:

```
github.com/sagernet/sing-box/transport/v2rayhttp.ResetTransport:
    relocation target golang.org/x/net/http2.(*Transport).connPool not defined
github.com/xchacha20-poly1305/sing-trusttunnel.forceCloseAllConnections: … same
```

## Выводы для плана

1. **V-D01 подтверждён полноценно.** Правка из карточки (закоммитить сгенерированный пакет) —
   необходима и достаточна для компиляции: с `gen/` компилируется всё. Заодно уточнение к карточке:
   при `go_package = "./;gen"` и `paths=source_relative` `protoc-gen-go` выдаёт `package gen`, и этот
   пакет **импортируется** как `ThroneCore/gen` — то есть относительный `go_package` сам по себе сборку
   не ломает; ломает отсутствие файлов, а `"./;gen"` стреляет только когда другой `.proto` импортирует
   `libcore.proto` (это измерено отдельно группой C).
2. **Новая находка (не в плане):** `third_party/sing-box/transport/v2rayhttp/force_close.go:46` делает
   `//go:linkname` на **неэкспортированный метод** `golang.org/x/net/http2.(*Transport).connPool`.
   На Go 1.27.3 (колесо `go-bin`) символ не попадает в объектный файл, и линковка падает, хотя
   компиляция проходит. `-ldflags=-checklinkname=0` и `-gcflags=golang.org/x/net/http2=-l` это **не**
   лечат (проверено). Значит сборка ядра зависит от конкретной версии тулчейна; проверить Go 1.26 здесь
   нельзя — `GOTOOLCHAIN=local` вынужденный, загрузка тулчейнов заблокирована. Это стоит зафиксировать
   в плане как отдельную карточку: либо пин тулчейна в CI, либо отказ от `go:linkname` в пользу
   публичного API (`Transport.CloseIdleConnections`/`ForceAttemptHTTP2`).
3. `go vet ./...` на этом дереве не запускается по той же причине, что и `go build` (V-D01), но после
   генерации `gen/` проходит — то есть группа C в `tools/verify/run_all.py` может проверять реальные
   тесты ядра, а не только собственный `tools/verify/go`.
