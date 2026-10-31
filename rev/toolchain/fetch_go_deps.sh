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
# Two module paths point at the same code: the repo replaces sagernet/wireguard-go
# with the throneproj fork, and vendored sing-box imports golang.zx2c4.com/wireguard.
clone WireGuard/wireguard-go   ""           wireguard-go
clone go4org/mem               ""           go4org-mem
clone go4org/netipx            ""           go4org-netipx
clone quic-go/qpack           v0.5.1       qpack           # what quic-go 0.55 asks for

# +incompatible modules ship without go.mod; a directory replace requires one.
[ -f "$MODS/capnproto2/go.mod" ] || printf 'module zombiezen.com/go/capnproto2\n\ngo 1.20\n' > "$MODS/capnproto2/go.mod"
# gvisor HEAD carries a stray test file that mixes packages in one directory.
rm -f "$MODS/gvisor/pkg/tcpip/stack/bridge_test.go"

# Stubs for windows-only modules hosted on unreachable domains.
for m in "golang.zx2c4.com/wintun:wintun" "golang.zx2c4.com/wireguard/windows:windows"; do
  # printf, not echo: the trailing newline would become a trailing '-' in the path
  path=${m%%:*}; pkg=${m##*:}; dir="$MODS/stub-$(printf '%s' "$path" | tr -c 'a-z0-9' '-')"
  mkdir -p "$dir"
  [ -f "$dir/go.mod" ] || printf 'module %s\n\ngo 1.20\n' "$path" > "$dir/go.mod"
  [ -f "$dir/pkg.go" ] || printf '// Review-only stub: unreachable domain, windows-only, unused on linux.\npackage %s\n' "$pkg" > "$dir/pkg.go"
done
cp -r "$MODS/wireguard-go" "$MODS/wireguard-zx2c4" 2>/dev/null || true

# Build the review modfile: repo's go.mod minus the dead fork pins, plus local replaces.
python3 - "$CORE/go.mod" "$MODFILE" <<'GOPY'
import sys, re

src = open(sys.argv[1], encoding="utf-8").read().split("\n")

# Modules this script replaces locally. Any existing `replace` for the same
# left-hand side must go first: Go answers a second one with "conflicting
# replacements" instead of letting the modfile override go.mod.
LOCAL = {
    "filippo.io/edwards25519": "/tmp/mods/edwards25519",
    "golang.org/x/net": "/tmp/mods/golang-net",
    "golang.org/x/crypto": "/tmp/mods/golang-crypto",
    "golang.org/x/sys": "/tmp/mods/golang-sys",
    "golang.org/x/text": "/tmp/mods/golang-text",
    "golang.org/x/sync": "/tmp/mods/golang-sync",
    "golang.org/x/time": "/tmp/mods/golang-time",
    "golang.org/x/term": "/tmp/mods/golang-term",
    "golang.org/x/mod": "/tmp/mods/golang-mod",
    "golang.org/x/tools": "/tmp/mods/golang-tools",
    "golang.org/x/oauth2": "/tmp/mods/golang-oauth2",
    "golang.org/x/lint": "/tmp/mods/golang-lint",
    "golang.org/x/image": "/tmp/mods/golang-image",
    "golang.org/x/exp": "/tmp/mods/golang-exp",
    "golang.org/x/telemetry": "/tmp/mods/telemetry",
    "google.golang.org/grpc": "/tmp/mods/grpc-go",
    "google.golang.org/protobuf": "/tmp/mods/protobuf-go",
    "google.golang.org/genproto/googleapis/rpc": "/tmp/mods/genproto/googleapis/rpc",
    "go.uber.org/zap": "/tmp/mods/zap",
    "go.uber.org/zap/exp": "/tmp/mods/zap/exp",
    "go.uber.org/multierr": "/tmp/mods/multierr",
    "go.uber.org/goleak": "/tmp/mods/goleak",
    "go.uber.org/mock": "/tmp/mods/mock",
    "gopkg.in/yaml.v2": "/tmp/mods/gopkg-yaml-2",
    "gopkg.in/yaml.v3": "/tmp/mods/yaml3",
    "gopkg.in/check.v1": "/tmp/mods/check",
    "go.yaml.in/yaml/v3": "/tmp/mods/goyaml",
    "cloud.google.com/go/compute/metadata": "/tmp/mods/cloudgo/compute/metadata",
    "zombiezen.com/go/capnproto2": "/tmp/mods/capnproto2",
    "lukechampine.com/blake3": "/tmp/mods/blake3",
    "gvisor.dev/gvisor": "/tmp/mods/gvisor",
    "golang.zx2c4.com/wintun": "/tmp/mods/stub-golang-zx2c4-com-wintun",
    "golang.zx2c4.com/wireguard/windows": "/tmp/mods/stub-golang-zx2c4-com-wireguard-windows",
    "golang.zx2c4.com/wireguard": "/tmp/mods/wireguard-zx2c4",
    "github.com/sagernet/wireguard-go": "/tmp/mods/wireguard-go",
    "github.com/sagernet/sing-tun": "/tmp/mods/sing-tun",
    "github.com/sagernet/sing": "/tmp/mods/sing",
    "github.com/sagernet/gliderssh": "/tmp/mods/gliderlabs-ssh",
    "github.com/xtls/xray-core": "/tmp/mods/xray-core",
    # go4.org is imported by sing / sing-tun; its vanity domain is unreachable
    # here just like golang.org's.
    "go4.org/mem": "/tmp/mods/go4org-mem",
    "go4.org/netipx": "/tmp/mods/go4org-netipx",
}

def lhs(line):
    m = re.match(r"replace\s+(\S+)(?:\s+v\S+)?\s+=>", line.strip())
    return m.group(1) if m else None

out, in_block, dropped = [], False, []
for line in src:
    s = line.strip()
    if s.startswith("replace ("):
        in_block = True
        out.append(line)
        continue
    if in_block and s == ")":
        in_block = False
        out.append(line)
        continue
    target = lhs(line) if s.startswith("replace") else (lhs("replace " + s) if in_block else None)
    if target in LOCAL:
        dropped.append(target)
        continue
    out.append(line)

open(sys.argv[2], "w", encoding="utf-8").write(
    "\n".join(out) + "\n\n"
    + "// review-only: the vanity domains are unreachable here, everything is a local clone\n"
    + "".join("replace %s => %s\n" % (m, d) for m, d in LOCAL.items()))
print("modfile written:", sys.argv[2], "| dropped shadowed replaces:", sorted(set(dropped)))
GOPY
echo "done. next: bash rev/toolchain/build_go.sh"
