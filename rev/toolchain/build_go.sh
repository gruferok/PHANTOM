#!/usr/bin/env bash
# Runs the empirical checks from rev/4_V4.md. Assumes fetch_go_deps.sh has run.
#
# Expect:  9 packages build on linux, winipcfg fails on linux/darwin and builds on
#          windows, one test package passes, go vet reports the double return nil.
set -uo pipefail
REPO_ROOT=$(cd "$(dirname "$0")/../.." && pwd)
CORE="$REPO_ROOT/SOURCE_CODE/core/server"
MODFILE=${MODFILE:-/tmp/go.review.mod}
export GOPROXY=off GOFLAGS=-mod=mod GOSUMDB=off GOPRIVATE='*' GOTOOLCHAIN=local
cd "$CORE"

echo "== V2-105: winipcfg per platform =="
for os in linux darwin windows; do
  printf '  GOOS=%-8s ' "$os"
  if GOOS=$os go build -modfile="$MODFILE" ./internal/boxdns/winipcfg/ >/dev/null 2>&1; then echo "build OK"; else echo "build FAIL"; fi
done

echo "== packages that build on linux =="
ok=0; bad=0
for p in ./parentcheck ./internal/slot ./internal/process ./internal/boxdns ./ipc \
         ./internal/wg ./internal/browsercdp ./internal/boxbox ./test_utils ./internal/boxmain; do
  if go build -modfile="$MODFILE" "$p" >/dev/null 2>&1; then ok=$((ok+1)); else bad=$((bad+1)); echo "  FAIL $p"; fi
done
echo "  built: $ok, failed: $bad"

echo "== V2-319: go vet (GOOS=windows) =="
GOOS=windows go vet -modfile="$MODFILE" ./internal/boxdns 2>&1 | grep -E "unreachable|%w" | sed 's/^/  /' | head -5

echo "== tests =="
go test -modfile="$MODFILE" -count=1 ./internal/browsercdp 2>&1 | tail -1 | sed 's/^/  /'

echo "== gofmt =="
GOFMT="$(go env GOROOT)/bin/gofmt"
echo "  not gofmt-ed: $("$GOFMT" -l "$REPO_ROOT/SOURCE_CODE/core" 2>/dev/null | grep -v third_party | wc -l)"
