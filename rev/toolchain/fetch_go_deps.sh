#!/usr/bin/env bash
# Reproduces the Go toolchain used in rev/4_V4.md.
#
# Problem: this sandbox reaches github.com and pypi.org only. proxy.golang.org is
# blocked, and the pinned fork revisions in core/server/go.mod no longer exist,
# so `go mod download` cannot complete. What works:
#   * Go itself comes from pypi (go-bin), cmake/ninja likewise;
#   * every vanity module (golang.org/x/*, google.golang.org/*, go.uber.org/*, ...)
#     is replaced by a local git clone through `-modfile`;
#   * the repo's go.mod/go.sum are never touched.
#
# Usage:  bash rev/toolchain/fetch_go_deps.sh && bash rev/toolchain/build_go.sh
set -euo pipefail
REPO_ROOT=$(cd "$(dirname "$0")/../.." && pwd)
CORE="$REPO_ROOT/SOURCE_CODE/core/server"
MODS=${MODS:-/tmp/mods}
MODFILE=${MODFILE:-/tmp/go.review.mod}

pip3 install --break-system-packages -q go-bin cmake ninja || true
go version
mkdir -p "$MODS"

clone() { # repo tag dir
  local repo=$1 tag=$2 dir="$MODS/$3"
  [ -d "$dir" ] && { echo "skip $3"; return; }
  git clone -q --depth 1 ${tag:+--branch "$tag"} "https://github.com/$repo" "$dir" \
    && echo "ok   $repo${tag:+@$tag}" || echo "FAIL $repo${tag:+@$tag}"
}

clone golang/net            v0.57.0         golang-net
clone golang/crypto         v0.54.0         golang-crypto
clone golang/sys            v0.47.0         golang-sys
clone golang/text           v0.40.0         golang-text
clone golang/sync           v0.22.0         golang-sync
clone golang/time           v0.15.0         golang-time
clone golang/term           v0.45.0         golang-term
clone golang/mod            v0.37.0         golang-mod
clone golang/tools          v0.47.0         golang-tools
clone golang/oauth2         v0.36.0         golang-oauth2
clone golang/lint           ""              golang-lint
clone golang/image          ""              golang-image
clone golang/exp            ""              golang-exp
clone golang/telemetry      ""              telemetry
clone grpc/grpc-go          v1.82.1         grpc-go
clone protocolbuffers/protobuf-go v1.36.11 protobuf-go
clone uber-go/zap           v1.27.1         zap
clone uber-go/multierr      v1.11.0         multierr
clone uber-go/goleak        ""              goleak
clone uber-go/mock          ""              mock
clone go-yaml/yaml          v2.4.0          gopkg-yaml-2
clone go-yaml/yaml          v3.0.1          yaml3
clone yaml/go-yaml          ""              goyaml
clone go-check/check        ""              check
clone FiloSottile/edwards25519 v1.2.0       edwards25519
clone throneproj/Xray-core  v25.10.15       xray-core
clone gliderlabs/ssh        ""              gliderlabs-ssh   # stand-in for the deleted sagernet/gliderssh
clone SagerNet/sing-tun     ""              sing-tun        # HEAD: the pinned revision is gone
clone SagerNet/sing         ""              sing
clone google/gvisor         ""              gvisor
clone googleapis/go-genproto ""             genproto
clone zombiezen/go-capnproto2 ""            capnproto2      # +incompatible, needs a synthesized go.mod
clone lukechampine/blake3   ""              blake3
clone googleapis/google-cloud-go ""         cloudgo

# +incompatible modules ship without go.mod; a directory replace requires one.
[ -f "$MODS/capnproto2/go.mod" ] || printf 'module zombiezen.com/go/capnproto2\n\ngo 1.20\n' > "$MODS/capnproto2/go.mod"
# gvisor HEAD carries a stray test file that mixes packages in one directory.
rm -f "$MODS/gvisor/pkg/tcpip/stack/bridge_test.go"

# Stubs for windows-only modules hosted on unreachable domains.
for m in "golang.zx2c4.com/wintun:wintun" "golang.zx2c4.com/wireguard/windows:windows"; do
  path=${m%%:*}; pkg=${m##*:}; dir="$MODS/stub-$(echo "$path" | tr -c 'a-z0-9' '-')"
  mkdir -p "$dir"
  [ -f "$dir/go.mod" ] || printf 'module %s\n\ngo 1.20\n' "$path" > "$dir/go.mod"
  [ -f "$dir/pkg.go" ] || printf '// Review-only stub: unreachable domain, windows-only, unused on linux.\npackage %s\n' "$pkg" > "$dir/pkg.go"
done
cp -r "$MODS/wireguard-go" "$MODS/wireguard-zx2c4" 2>/dev/null || true

# Build the review modfile: repo's go.mod minus the dead fork pins, plus local replaces.
python3 - "$CORE/go.mod" "$MODFILE" <<'PY'
import sys, re
src = open(sys.argv[1], encoding="utf-8").read().split("\n")
drop = ("replace github.com/xtls/xray-core",)
out, skip_block = [], False
for line in src:
    s = line.strip()
    if s.startswith("replace ("):
        skip_block = True; out.append(line); continue
    if skip_block and s == ")":
        skip_block = False; out.append(line); continue
    if skip_block and s.startswith("github.com/xtls/xray-core"):
        continue
    if any(s.startswith(d) for d in drop):
        continue
    out.append(line)
repl = """replace filippo.io/edwards25519 => /tmp/mods/edwards25519
replace golang.org/x/net => /tmp/mods/golang-net
replace golang.org/x/crypto => /tmp/mods/golang-crypto
replace golang.org/x/sys => /tmp/mods/golang-sys
replace golang.org/x/text => /tmp/mods/golang-text
replace golang.org/x/sync => /tmp/mods/golang-sync
replace golang.org/x/time => /tmp/mods/golang-time
replace golang.org/x/term => /tmp/mods/golang-term
replace golang.org/x/mod => /tmp/mods/golang-mod
replace golang.org/x/tools => /tmp/mods/golang-tools
replace golang.org/x/oauth2 => /tmp/mods/golang-oauth2
replace golang.org/x/lint => /tmp/mods/golang-lint
replace golang.org/x/image => /tmp/mods/golang-image
replace golang.org/x/exp => /tmp/mods/golang-exp
replace golang.org/x/telemetry => /tmp/mods/telemetry
replace google.golang.org/grpc => /tmp/mods/grpc-go
replace google.golang.org/protobuf => /tmp/mods/protobuf-go
replace google.golang.org/genproto/googleapis/rpc => /tmp/mods/genproto/googleapis/rpc
replace go.uber.org/zap => /tmp/mods/zap
replace go.uber.org/zap/exp => /tmp/mods/zap/exp
replace go.uber.org/multierr => /tmp/mods/multierr
replace go.uber.org/goleak => /tmp/mods/goleak
replace go.uber.org/mock => /tmp/mods/mock
replace gopkg.in/yaml.v2 => /tmp/mods/gopkg-yaml-2
replace gopkg.in/yaml.v3 => /tmp/mods/yaml3
replace gopkg.in/check.v1 => /tmp/mods/check
replace go.yaml.in/yaml/v3 => /tmp/mods/goyaml
replace cloud.google.com/go/compute/metadata => /tmp/mods/cloudgo/compute/metadata
replace zombiezen.com/go/capnproto2 => /tmp/mods/capnproto2
replace lukechampine.com/blake3 => /tmp/mods/blake3
replace gvisor.dev/gvisor => /tmp/mods/gvisor
replace golang.zx2c4.com/wintun => /tmp/mods/stub-golang-zx2c4-com-wintun
replace golang.zx2c4.com/wireguard/windows => /tmp/mods/stub-golang-zx2c4-com-wireguard-windows
replace golang.zx2c4.com/wireguard => /tmp/mods/wireguard-zx2c4
replace github.com/sagernet/wireguard-go => /tmp/mods/wireguard-go
replace github.com/sagernet/sing-tun => /tmp/mods/sing-tun
replace github.com/sagernet/sing => /tmp/mods/sing
replace github.com/sagernet/gliderssh => /tmp/mods/gliderlabs-ssh
replace github.com/xtls/xray-core => /tmp/mods/xray-core
"""
open(sys.argv[2], "w", encoding="utf-8").write("\n".join(out) + "\n\n" + repl)
print("modfile written:", sys.argv[2])
PY
echo "done. next: bash rev/toolchain/build_go.sh"
