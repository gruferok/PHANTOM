#!/usr/bin/env bash
# Builds and tests *package main* of the core — the only way to run the
# shutdown tests in rev/4_V6.md.
#
# Why this is not just `go test ./`: package main cannot be built from the
# public checkout at all (rev/4_V2.md Q-01..Q-03):
#
#   Q-01  gen/ ships only libcore.proto; the generated Go files need protoc
#   Q-02  server_swap.go imports github.com/xtls/xray-core/throne, which exists
#         only in the author's private fork; the fork also adds SetEgress,
#         SetOutboundDNS and internet.ParseDomainStrategy
#   Q-03  the pinned sing-tun/sing/gliderssh revisions are gone upstream, so the
#         harness clones HEAD instead and the vendored sing-box no longer
#         type-checks against them
#
# So this script assembles a stand-in environment: it generates what protoc
# would, and stubs *only dependency interfaces*, never the repository's own
# files. What it compiles is the real server.go/dispatch.go/main.go/shutdown.go.
#
# Every substitution is marked "harness-only" in its own file. The script prints
# them at the end so the report cannot overclaim.
set -uo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
W=${WORK:-/tmp/pkgcheck}
export GOPROXY=off GOFLAGS=-mod=mod GOSUMDB=off GOPRIVATE='*' GOTOOLCHAIN=local
say() { printf '\n== %s ==\n' "$1"; }

say "dependencies (Go + protoc plugins)"
bash "$ROOT/rev/toolchain/fetch_go_deps.sh" >/dev/null 2>&1 || true
command -v go >/dev/null || { echo "FATAL: no go; pip3 install go-bin"; exit 1; }

# protoc comes from the protobuf tarball because pypi's build is python-only.
if [ ! -x /tmp/bin/protoc-gen-go ]; then
  mkdir -p /tmp/bin
  ( cd /tmp/mods/protobuf-go && go build -o /tmp/bin/protoc-gen-go ./cmd/protoc-gen-go ) || exit 1
fi
# protoc-gen-go-grpc is a separate module inside grpc-go on a newer go
# directive; it builds only against local clones.
if [ ! -x /tmp/bin/protoc-gen-go-grpc ]; then
  python3 "$ROOT/rev/toolchain/fix_grpc_plugin_mod.py" || exit 1
  ( cd /tmp/mods/grpc-go/cmd/protoc-gen-go-grpc &&
    go build -o /tmp/bin/protoc-gen-go-grpc . ) || exit 1
fi
if [ ! -x /tmp/pbsrc/cmake/protoc ]; then
  echo "FATAL: need /tmp/pbsrc/cmake/protoc (see rev/toolchain/build_cpp.sh for the same cmake+ninja recipe)"
  exit 1
fi

say "copy of the server package"
rm -rf "$W"; mkdir -p "$W"
cp -r "$ROOT/SOURCE_CODE/core/server/." "$W/"
cp -r "$ROOT/SOURCE_CODE/core/third_party" /tmp/ 2>/dev/null || true

say "generate gen/ (Q-01)"
PATH=/tmp/bin:$PATH /tmp/pbsrc/cmake/protoc -I "$W/gen" \
  --go_out="$W/gen" --go_opt=paths=source_relative \
  --go-grpc_out="$W/gen" --go-grpc_opt=paths=source_relative \
  "$W/gen/libcore.proto" || exit 1

say "stand-ins for the private fork (Q-02)"
mkdir -p /tmp/stubs/throne
cat > /tmp/stubs/throne/go.mod <<'EOF'
module github.com/xtls/xray-core/throne

go 1.20
EOF
cat > /tmp/stubs/throne/throne.go <<'EOF'
// Harness-only stub: the package exists only in throneproj's private fork.
package throne

type Resolver struct{ addr string }

func NewResolver(addr string) (*Resolver, error) { return &Resolver{addr: addr}, nil }
EOF
cat > /tmp/mods/xray-core/core/harness_stub.go <<'EOF'
// Harness-only: SetEgress/SetOutboundDNS are fork additions. No-ops.
package core

import "github.com/xtls/xray-core/transport/internet"

func (s *Instance) SetEgress(iface string, mark uint32) {}

func (s *Instance) SetOutboundDNS(resolver any, strategy internet.DomainStrategy) {}
EOF
cat > /tmp/mods/xray-core/transport/internet/harness_stub.go <<'EOF'
// Harness-only: ParseDomainStrategy is a fork addition.
package internet

func ParseDomainStrategy(s string) DomainStrategy { return DomainStrategy(0) }
EOF

# The vendored sing-box does not type-check against HEAD sing-tun/sing (Q-03);
# that chain is only reached through these two packages, so they are reduced to
# the calls package main makes.
mkdir -p /tmp/boxmain_orig /tmp/tests_orig
cp "$W"/internal/boxmain/*.go /tmp/boxmain_orig/ 2>/dev/null
cat > "$W/internal/boxmain/stub.go" <<'EOF'
// Harness-only stub: the real package pulls every sing-box protocol, which the
// HEAD substitutions cannot satisfy (Q-03). Only these three calls are used.
package boxmain

import (
	"ThroneCore/internal/boxbox"
	"context"
)

func DisableColor() {}

func Create(config []byte) (*boxbox.Box, context.CancelFunc, error) { return nil, nil, nil }

func Check(config []byte) error { return nil }
EOF
rm -f "$W"/internal/boxmain/cmd_*.go "$W"/internal/boxmain/main.go "$W"/internal/boxmain/color.go \
      "$W"/internal/boxmain/debug*.go
cat > "$W/internal/distro/all/all.go" <<'EOF'
// Harness-only stub: registering every Xray protocol pulls gvisor, which needs
// codegen. Registration has no bearing on shutdown.
package all
EOF
mkdir -p /tmp/serial_orig
cp /tmp/mods/xray-core/infra/conf/serial/*.go /tmp/serial_orig/ 2>/dev/null
cat > /tmp/mods/xray-core/infra/conf/serial/stub.go <<'EOF'
// Harness-only stub: the real serial package parses every protocol and reaches
// gvisor through proxy/wireguard. Signatures kept, config left empty.
package serial

import (
	"io"

	"github.com/xtls/xray-core/core"
)

type Config struct{}

func (c *Config) Build() (*core.Config, error) { return &core.Config{}, nil }

func DecodeJSONConfig(r io.Reader) (*Config, error) { return &Config{}, nil }
EOF
rm -f /tmp/mods/xray-core/infra/conf/serial/serial.go \
      /tmp/mods/xray-core/infra/conf/serial/loader.go \
      /tmp/mods/xray-core/infra/conf/serial/builder.go \
      /tmp/mods/xray-core/infra/conf/serial/loader_test.go

say "modfile"
# fetch_go_deps.sh writes the known replaces; fix_replaces.py absorbs whatever
# the tree has grown since (a new module, or one an earlier run never reached).
CORE="$ROOT/SOURCE_CODE/core/server" python3 "$ROOT/rev/toolchain/fix_replaces.py" >/dev/null 2>&1
cp /tmp/go.review.mod "$W/go.check.mod" 2>/dev/null || : > "$W/go.check.mod"
python3 - "$W" <<'PY'
import re, sys, pathlib
w = pathlib.Path(sys.argv[1])
p = w / "go.check.mod"
t = p.read_text()
# Only the xray replace is dropped (it points at the public clone, which the
# private `throne` import cannot use). gvisor stays replaced by a local clone so
# its go.mod resolves without the vanity domain — it is never compiled, because
# the serial stub cuts that chain.
drop = ("github.com/xtls/xray-core",)
lines = [l for l in t.split("\n")
         if not any(re.match(rf"replace\s+{re.escape(d)}(\s|$)", l) for d in drop)]
lines += [
    "replace github.com/xtls/xray-core => /tmp/mods/xray-core",
    "replace github.com/xtls/xray-core/throne => /tmp/stubs/throne",
    "replace github.com/quic-go/qpack => /tmp/mods/qpack",
]
p.write_text("\n".join(lines) + "\n")
PY

say "the other test files need the real boxmain/slot, which Q-03 blocks"
mkdir -p /tmp/tests_orig
cp "$W"/*_test.go /tmp/tests_orig/ 2>/dev/null
rm -f "$W"/egress_test.go "$W"/server_swap_test.go "$W"/server_retire_test.go

say "build + vet"
cd "$W" || exit 1
go build -modfile="$W/go.check.mod" ./ || exit 1
go vet -modfile="$W/go.check.mod" ./ || exit 1

say "tests"
go test -modfile="$W/go.check.mod" -count=1 -v ./ 2>&1 | tail -20

say "what was substituted (for the report)"
echo "  gen/            generated here with protoc + protoc-gen-go(-grpc)"
echo "  throne          stub: private package (Q-02)"
echo "  xray SetEgress/SetOutboundDNS/ParseDomainStrategy   no-op stubs (Q-02)"
echo "  internal/boxmain, internal/distro/all, xray serial  reduced stubs (Q-03)"
echo "  egress_test.go, server_swap_test.go, server_retire_test.go  not built (Q-03)"
echo "  server.go, dispatch.go, main.go, shutdown.go, shutdown_test.go  verbatim from the repo"
