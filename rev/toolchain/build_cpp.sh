#!/usr/bin/env bash
# Syntax-checks every .cpp of the desktop client, the way rev/4_V5.md did it.
#
# What it assembles from scratch (nothing of this exists in a bare sandbox):
#   * Qt 6.8.3 headers      <- github.com/qt/qtbase tarball, include tree rebuilt
#                              by setup_qt_headers.py (stands in for configure+syncqt)
#   * libcore.pb.h          <- spb-protoc, built from 3rdparty/simple-protobuf
#   * srslist.h             <- not in the repo; fetched from the URL the project's own
#                              mobile script names (see Q-11)
#   * ui_*.h                <- mini_uic.py (stand-in for uic; declarations only)
#
# Expected on a clean tree: 181 of 198 files compile, 6 fail on a foreign SDK
# (windows.h / CoreFoundation), 11 fail on the six defects Q-05..Q-10.
set -uo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
QT_TAG=${QT_TAG:-v6.8.3}
WORK=${WORK:-/tmp/cppcheck}
mkdir -p "$WORK"

# --- Qt headers ------------------------------------------------------------
if [ ! -d "$WORK/qtbase" ]; then
  curl -sL "https://codeload.github.com/qt/qtbase/tar.gz/refs/tags/$QT_TAG" | tar xz -C "$WORK"
  mv "$WORK/qtbase-${QT_TAG#v}" "$WORK/qtbase"
fi
python3 "$ROOT/rev/toolchain/setup_qt_headers.py" "$WORK/qtbase" "$WORK/qtinclude"
QINC="-I$WORK/qtinclude -I$WORK/qtinclude/QtCore -I$WORK/qtinclude/QtGui -I$WORK/qtinclude/QtWidgets"
QINC="$QINC -I$WORK/qtinclude/QtNetwork -I$WORK/qtinclude/QtDBus -I$WORK/qtinclude/QtTest"

# --- generated headers -----------------------------------------------------
if [ ! -x "$WORK/spb-build/src/spb-proto-compiler/spb-protoc" ]; then
  python3 -m cmake -S "$ROOT/SOURCE_CODE/pc/3rdparty/simple-protobuf" -B "$WORK/spb-build" \
      -G Ninja -DCMAKE_BUILD_TYPE=Release -DSPB_PROTO_USE_CLANG_FORMAT=OFF \
      -DCMAKE_POLICY_VERSION_MINIMUM=3.12 \
      -DCMAKE_CXX_FLAGS="-Wno-error=restrict -Wno-error" >/dev/null
  python3 -m ninja -C "$WORK/spb-build" spb-protoc >/dev/null
  if [ ! -x "$WORK/spb-build/src/spb-proto-compiler/spb-protoc" ]; then
    echo "FATAL: spb-protoc did not build; generated headers are missing" >&2
    exit 1
  fi
fi
# spb-protoc writes <out>/<basename>.pb.h and silently does nothing for an
# absolute input path, so run it from the repo root with a relative one.
mkdir -p "$WORK/gen/core/server/gen"
(cd "$ROOT" && "$WORK/spb-build/src/spb-proto-compiler/spb-protoc" \
    --cpp_out "$WORK/gen" SOURCE_CODE/core/server/gen/libcore.proto >/dev/null)
mv "$WORK/gen/libcore.pb.h" "$WORK/gen/core/server/gen/libcore.pb.h"

if [ ! -f "$WORK/gen/srslist.h" ]; then
  curl -s "https://api.github.com/repos/throneproj/routeprofiles/contents/srslist.h?ref=rule-set" \
    | python3 -c "import json,sys,base64;d=json.load(sys.stdin);sys.stdout.buffer.write(base64.b64decode(d['content']))" \
    > "$WORK/gen/srslist.h"
fi
printf '#pragma once\n#define NKR_VERSION "0.0.0-review"\n' > "$WORK/gen/NkrVersion.h"

find "$ROOT/SOURCE_CODE/pc" -name '*.ui' > "$WORK/uilist.txt"
python3 "$ROOT/rev/toolchain/mini_uic.py" "$WORK/gen" $(cat "$WORK/uilist.txt") >/dev/null

# --- compile ---------------------------------------------------------------
cd "$ROOT"
mkdir -p "$WORK/log"
find SOURCE_CODE/pc/src -name '*.cpp' | sort > "$WORK/cpplist.txt"
cat > "$WORK/cc.sh" <<INNER
#!/bin/bash
f="\$1"; out="$WORK/log/\$(echo "\$f" | tr '/' '_').log"
g++ -std=c++20 -fsyntax-only -fPIC -DQT_MESSAGELOGCONTEXT $QINC \\
    -I SOURCE_CODE/pc -I SOURCE_CODE/pc/src -I SOURCE_CODE/pc/include \\
    -I SOURCE_CODE/pc/src/include -I "$WORK/gen" \\
    -I SOURCE_CODE/pc/3rdparty/simple-protobuf/include "\$f" > "\$out" 2>&1
echo "\$? \$f"
INNER
chmod +x "$WORK/cc.sh"
xargs -a "$WORK/cpplist.txt" -P "${JOBS:-8}" -n 1 "$WORK/cc.sh" > "$WORK/result.txt" 2>&1

echo "compiled: $(grep -c '^0 ' "$WORK/result.txt") / $(wc -l < "$WORK/cpplist.txt")"
echo "--- failures ---"
grep -v '^0 ' "$WORK/result.txt" | while read -r _ f; do
  log="$WORK/log/$(echo "$f" | tr '/' '_').log"
  printf '%-55s %s\n' "$f" "$(grep -m1 'error:' "$log" | sed 's/.*error: //' | cut -c1-70)"
done
