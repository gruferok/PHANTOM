#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
PC_DIR="${REPO_ROOT}/SOURCE_CODE/pc"
BUILD_DIR="${PC_DIR}/build/linux-ninja"
DIST_DIR="${REPO_ROOT}/PC_CLEAN_BUILD_LINUX"

RUN_TESTS=0
FETCH_GEO=0
FETCH_CRONET=0
UNITY_BUILD="OFF"

for arg in "$@"; do
  case "${arg}" in
    --run-tests) RUN_TESTS=1 ;;
    --fetch-geo) FETCH_GEO=1 ;;
    --fetch-cronet) FETCH_CRONET=1 ;;
    --unity) UNITY_BUILD="ON" ;;
    *) echo "Unknown option: ${arg}" >&2; exit 2 ;;
  esac
done

for cmd in cmake ninja go; do
  command -v "${cmd}" >/dev/null 2>&1 || {
    echo "Error: '${cmd}' is required but not found in PATH." >&2
    exit 1
  }
done

mkdir -p "${DIST_DIR}/config"
cp -rn "${REPO_ROOT}/PC_CLEAN_BUILD/config/." "${DIST_DIR}/config/" 2>/dev/null || true

if [[ "${FETCH_GEO}" == "1" ]]; then
  curl -fsSL "https://github.com/Loyalsoldier/v2ray-rules-dat/releases/latest/download/geoip.dat" -o "${DIST_DIR}/geoip.dat"
  curl -fsSL "https://github.com/Loyalsoldier/v2ray-rules-dat/releases/latest/download/geosite.dat" -o "${DIST_DIR}/geosite.dat"
elif [[ -s "${REPO_ROOT}/PC_CLEAN_BUILD/geoip.dat" ]] && [[ $(wc -c < "${REPO_ROOT}/PC_CLEAN_BUILD/geoip.dat") -gt 1024 ]]; then
  cp -f "${REPO_ROOT}/PC_CLEAN_BUILD/geoip.dat" "${DIST_DIR}/geoip.dat"
  cp -f "${REPO_ROOT}/PC_CLEAN_BUILD/geosite.dat" "${DIST_DIR}/geosite.dat"
fi

echo "=== Step 1/2: Building PhantomCore (all protocols) ==="
RUN_TESTS="${RUN_TESTS}" FETCH_CRONET="${FETCH_CRONET}" \
  "${SCRIPT_DIR}/build_core.sh" "${DIST_DIR}/PhantomCore"

echo "=== Step 2/2: Building PHANTOM GUI (Qt6 + CMake + Ninja) ==="
export INPUT_VERSION="${INPUT_VERSION:-1.0.5}"
TESTS_FLAG="OFF"
if [[ "${RUN_TESTS}" == "1" ]]; then TESTS_FLAG="ON"; fi

cmake -S "${PC_DIR}" -B "${BUILD_DIR}" -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DPHANTOM_UNITY_BUILD="${UNITY_BUILD}" \
  -DPHANTOM_BUILD_TESTS="${TESTS_FLAG}"

cmake --build "${BUILD_DIR}" --target Throne --parallel
cp -f "${BUILD_DIR}/PHANTOM" "${DIST_DIR}/PHANTOM"
find "${BUILD_DIR}" -maxdepth 1 -name '*.qm' -exec cp -f {} "${DIST_DIR}/" \;

if [[ "${RUN_TESTS}" == "1" ]]; then
  echo "=== Running PC CTest suite ==="
  cmake --build "${BUILD_DIR}" --parallel
  ctest --test-dir "${BUILD_DIR}" --output-on-failure
fi

echo "=== Linux build complete: ${DIST_DIR} ==="
ls -lh "${DIST_DIR}"
