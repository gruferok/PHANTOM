#!/bin/sh
# Build the Go core with NO module proxy: every dependency comes from GitHub over https.
#
# The sandbox this was written in has an egress filter that allows github.com, pypi.org,
# files.pythonhosted.org and registry.npmjs.org by name, and nothing else. `proxy.golang.org`
# and `sum.golang.org` are *not* reachable, so the normal `go mod download` path is dead.
# GitHub, however, is reachable, and every module the core needs is either hosted there or
# has an official mirror there. This script mirrors them locally and writes a `go.work` with
# `replace` directives, so the build runs with `GOPROXY=off` and never touches the network.
#
#   tools/verify/go/github_only_build.sh /tmp/mirror /tmp/work [--build | --test]
#
# Verified against ae04af3 on 2026-10-26: 31 replaces, all packages of ThroneCore compile,
# `go build` stops at the link stage on a linkname symbol (see GITHUB_ONLY_BUILD.md).
set -eu

MIRROR=${1:-/tmp/gomirror}
WORKDIR=${2:-/tmp/phantom-build}
DO_BUILD=${3:-}
REPO=$(cd "$(dirname "$0")/../../.." && pwd)
MOD="$REPO/SOURCE_CODE/core/server"

mkdir -p "$MIRROR" "$WORKDIR"

# module path -> repo, pinned version (exact version from go.mod / go.sum)
tag_pins() {
    cat <<'EOF'
golang.org/x/net github.com/golang/net v0.57.0
golang.org/x/sys github.com/golang/sys v0.47.0
golang.org/x/crypto github.com/golang/crypto v0.54.0
golang.org/x/mod github.com/golang/mod v0.37.0
golang.org/x/text github.com/golang/text v0.40.0
golang.org/x/sync github.com/golang/sync v0.22.0
golang.org/x/term github.com/golang/term v0.45.0
golang.org/x/time github.com/golang/time v0.15.0
golang.org/x/oauth2 github.com/golang/oauth2 v0.36.0
golang.org/x/tools github.com/golang/tools v0.47.0
google.golang.org/protobuf github.com/protocolbuffers/protobuf-go v1.36.11
google.golang.org/grpc github.com/grpc/grpc-go v1.82.1
go.uber.org/zap github.com/uber-go/zap v1.27.1
go.uber.org/multierr github.com/uber-go/multierr v1.11.0
filippo.io/edwards25519 github.com/FiloSottile/edwards25519 v1.2.0
lukechampine.com/blake3 github.com/lukechampine/blake3 v1.4.1
gopkg.in/yaml.v2 github.com/go-yaml/yaml v2.4.0
gopkg.in/yaml.v3 github.com/go-yaml/yaml v3.0.1
go.yaml.in/yaml/v3 github.com/yaml/go-yaml v3.0.4
EOF
}

# module path -> repo, pinned commit (pseudo-versions; tags do not exist for these)
sha_pins() {
    cat <<'EOF'
golang.org/x/exp github.com/golang/exp 746e56fc9e2f
golang.org/x/mobile github.com/golang/mobile 4dd8f1dbf5d2
go4.org/netipx github.com/go4org/netipx fdeea329fbba
go4.org/mem github.com/go4org/mem ae6ca9944745
google.golang.org/genproto googleapis-go-genproto afd174a4e478
github.com/sagernet/sing-tun github.com/sagernet/sing-tun d67734281390
github.com/sagernet/gliderssh github.com/sagernet/gliderssh 2194faca5648
github.com/sagernet/wireguard-go github.com/throneproj/wireguard-go fa1854fe7880
github.com/xtls/xray-core github.com/throneproj/xray-core 735fffaa66af
golang.zx2c4.com/wireguard github.com/WireGuard/wireguard-go f333402bd9cb
gvisor.dev/gvisor github.com/google/gvisor 89a5d21be8f0
EOF
}

name() { printf '%s' "$1" | tr '/.' '__'; }

tag_pins | while read -r mod repo tag; do
    dir="$MIRROR/$(name "$mod")"
    [ -d "$dir" ] && continue
    git clone -q --depth 1 --branch "$tag" "https://$repo" "$dir" \
        && printf 'ok   %s @%s\n' "$mod" "$tag" \
        || printf 'FAIL %s @%s (%s)\n' "$mod" "$tag" "$repo"
done

sha_pins | while read -r mod repo sha; do
    case "$repo" in
        googleapis-go-genproto) dir="$MIRROR/$repo"; url=https://github.com/googleapis/go-genproto ;;
        *)                      dir="$MIRROR/$(name "$mod")"; url="https://$repo" ;;
    esac
    [ -d "$dir" ] && continue
    slug=${repo#github.com/}                     # the API wants owner/name, not a module path
    full=$(gh api "repos/$slug/commits/$sha" --jq .sha 2>/dev/null || true)
    [ ${#full} -eq 40 ] || full=$sha
    git clone -q --filter=blob:none "$url" "$dir" \
        && git -C "$dir" fetch -q --depth 1 origin "$full" \
        && git -C "$dir" checkout -q "$full" \
        && printf 'ok   %s @%s\n' "$mod" "$(printf '%s' "$full" | cut -c1-12)" \
        || printf 'FAIL %s @%s (%s)\n' "$mod" "$sha" "$repo"
done | sort

# Windows-only modules: their packages are never compiled on Linux, so an empty module with
# the right path is enough to satisfy the module graph. If something ever imports them, the
# build fails loudly instead of silently passing.
stub() { # module path
    dir="$MIRROR/stubs/$(name "$1")"
    mkdir -p "$dir"
    printf 'module %s\n\ngo 1.21\n' "$1" > "$dir/go.mod"
    printf '// Stub: needed only to resolve the module graph; see github_only_build.sh.\npackage stub\n' > "$dir/stub.go"
    printf '%s' "$dir"
}

# Modules that appear in the graph (as a requirement of a requirement) but are never
# compiled for this target: Windows-only packages and test/observability deps of grpc.
# If any of them ever gets imported, the build fails loudly rather than passing silently.
GRAPH_ONLY="
zombiezen.com/go/capnproto2
golang.zx2c4.com/wintun
golang.zx2c4.com/wireguard/windows
golang.org/x/lint
golang.org/x/xerrors
golang.org/x/telemetry
go.uber.org/goleak
gopkg.in/check.v1
google.golang.org/api
google.golang.org/grpc/examples
cloud.google.com/go
cloud.google.com/go/storage
cloud.google.com/go/bigquery
cloud.google.com/go/datastore
honnef.co/go/tools
go.opentelemetry.io/proto/otlp
go.opentelemetry.io/otel
go.opentelemetry.io/otel/metric
go.opentelemetry.io/otel/trace
go.opentelemetry.io/otel/sdk
go.opentelemetry.io/otel/sdk/metric
go.opentelemetry.io/otel/exporters/prometheus
go.opentelemetry.io/contrib/instrumentation/google.golang.org/grpc/otelgrpc
go.opentelemetry.io/contrib/instrumentation/net/http/otelhttp
go.opentelemetry.io/contrib/detectors/gcp
"

{
    echo "go 1.26"
    echo
    echo "use $MOD"
    echo
    echo "replace ("
    { tag_pins; sha_pins; } | while read -r mod repo pin; do
        case "$mod" in
            google.golang.org/genproto) printf '\t%s => %s/googleapis-go-genproto\n' "$mod" "$MIRROR" ;;
            *) printf '\t%s => %s\n' "$mod" "$MIRROR/$(name "$mod")" ;;
        esac
    done
    # the genproto repo is a multi-module repo: /googleapis/rpc and /googleapis/api are
    # separate modules with their own go.mod, so they need subdirectory replaces
    for sub in googleapis/rpc googleapis/api; do
        printf '\tgoogle.golang.org/genproto/%s => %s/googleapis-go-genproto/%s\n' \
            "$sub" "$MIRROR" "$sub"
    done
    # submodule of the zap repo (own go.mod in exp/)
    printf '\tgo.uber.org/zap/exp => %s/exp\n' "$MIRROR/$(name go.uber.org/zap)"
    for mod in $GRAPH_ONLY; do
        printf '\t%s => %s\n' "$mod" "$(stub "$mod")"
    done
    echo ")"
} > "$WORKDIR/go.work"

echo "wrote $WORKDIR/go.work ($(grep -c '=>' "$WORKDIR/go.work") replaces)"

# Some modules are pulled in only by the module graph (test deps of grpc, otel, cloud).
# They are never compiled for this target, so a stub with just a go.mod is enough. Any that
# the build actually needs will fail loudly with "no Go files", which is the intended signal.
auto_stub() {
    cd "$MOD"
    i=0
    while [ $i -lt 80 ]; do
        out=$(GOWORK="$WORKDIR/go.work" GOPROXY=off GOSUMDB=off GOTOOLCHAIN=local go build . 2>&1 || true)
        mod=$(printf '%s\n' "$out" | grep -oE '[A-Za-z0-9._/-]+@v[^ :]*: module lookup disabled' \
              | head -1 | sed 's/@v.*//')
        [ -z "$mod" ] && break
        printf 'stub %s\n' "$mod"
        dir=$(stub "$mod")
        if ! grep -q "^\t$mod => " "$WORKDIR/go.work"; then
            sed -i "s|^replace (|replace (\n\t$mod => $dir|" "$WORKDIR/go.work"
        fi
        i=$((i + 1))
    done
    printf '%s\n' "$out"
}

# The toolchain is part of the contract: go.mod says `go 1.26`, and Go 1.27 fails at the link
# stage on a //go:linkname symbol that 1.27 no longer emits (see GITHUB_ONLY_BUILD.md).
toolchain_note() {
    v=$(go env GOVERSION 2>/dev/null | sed 's/^go//')
    case "$v" in
        1.26*|1.26) printf 'toolchain %s (matches go.mod: go 1.26)\n' "$v" ;;
        *)          printf 'toolchain %s — WARNING: go.mod asks for 1.26; 1.27 is known to fail\n' "$v" ;;
    esac
}

# gen/ is not in the tree (V-D01), so build in a scratch copy with it generated; that way this
# script measures the code, not the missing file.
prepare_copy() {
    dst=$1
    rm -rf "$dst"
    mkdir -p "$dst"
    cp -r "$REPO/SOURCE_CODE/core/." "$dst/core"
    # system python3 (grpc_tools lives there) + /tmp for protoc-gen-go / protoc-gen-go-grpc
    PATH="/tmp:/usr/local/bin:/usr/bin:/bin" python3 -m grpc_tools.protoc \
        -I "$dst/core/server/gen" \
        --go_out="$dst/core/server/gen" --go_opt=paths=source_relative \
        --go-grpc_out="$dst/core/server/gen" --go-grpc_opt=paths=source_relative \
        "$dst/core/server/gen/libcore.proto"
    sed -i "s|^use .*\$|use $dst/core/server|" "$WORKDIR/go.work"
}

# tags as documented, minus with_ech (deprecated in the vendored sing-box — see N8)
DOC_TAGS=$(grep -o 'tags "[^"]*"' "$REPO/DOCUMENTATION/BUILD_INSTRUCTIONS.md" | head -1 \
           | sed 's/tags "//; s/"$//; s/,with_ech//')
: "${DOC_TAGS:=with_gvisor,with_quic,with_dhcp,with_wireguard,with_shadowsocksr,with_utls}"

if [ "$DO_BUILD" = "--build" ] || [ "$DO_BUILD" = "--test" ]; then
    auto_stub
    toolchain_note
    prepare_copy /tmp/phantom-github-build
    cd /tmp/phantom-github-build/core/server
    printf 'build  tags=%s\n' "$DOC_TAGS"
    GOWORK="$WORKDIR/go.work" GOPROXY=off GOSUMDB=off GOTOOLCHAIN=local \
        go build -tags "$DOC_TAGS" -o /tmp/phantomcore . || { echo "BUILD FAILED"; exit 1; }
    printf 'binary %s bytes\n' "$(wc -c < /tmp/phantomcore)"
    if [ "$DO_BUILD" = "--test" ]; then
        # windows-only packages cannot build on linux; everything else must pass
        GOWORK="$WORKDIR/go.work" GOPROXY=off GOSUMDB=off GOTOOLCHAIN=local \
            go test -tags "$DOC_TAGS" -count=1 ./... 2>&1 | tee /tmp/phantom-go-test.log | tail -20
        # a bare "FAIL" line is go test's own summary; only package failures count
        if grep -E '^FAIL\t' /tmp/phantom-go-test.log | grep -v 'winipcfg' | grep -q .; then
            echo "TESTS FAILED"; exit 1
        fi
        grep -qE '^ok[[:space:]]+ThroneCore[[:space:]]' /tmp/phantom-go-test.log || { echo "core tests did not run"; exit 1; }
        echo "tests ok (windows-only package excluded)"
    fi
fi
