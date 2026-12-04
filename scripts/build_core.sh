#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
CORE_DIR="${REPO_ROOT}/SOURCE_CODE/core/server"

OS_NAME="$(uname -s | tr '[:upper:]' '[:lower:]')"
ARCH_RAW="$(uname -m)"
case "${ARCH_RAW}" in
  x86_64|amd64) GOARCH_VAL="amd64" ;;
  aarch64|arm64) GOARCH_VAL="arm64" ;;
  *) GOARCH_VAL="${ARCH_RAW}" ;;
esac

GOOS_VAL="${GOOS:-${OS_NAME}}"
GOARCH="${GOARCH:-${GOARCH_VAL}}"
CGO_ENABLED="${CGO_ENABLED:-0}"
OUT_PATH="${1:-${REPO_ROOT}/PC_CLEAN_BUILD_LINUX/PhantomCore}"
RUN_TESTS="${RUN_TESTS:-0}"
FETCH_CRONET="${FETCH_CRONET:-0}"

FULL_TAGS="with_gvisor,with_quic,with_dhcp,with_wireguard,with_utls,with_acme,with_clash_api,with_tailscale,with_ccm,with_ocm,with_cloudflared,with_naive_outbound,with_purego,with_usbip,with_openvpn,with_openconnect,with_grpc,with_v2ray_api,badlinkname,tfogo_checklinkname0,phantom_fork_rules"
LDFLAGS="-s -w -buildid= -X runtime.godebugDefault=multipathtcp=0,tlssha1=1,tlsunsafeekm=1 -checklinkname=0"

command -v go >/dev/null 2>&1 || {
  echo "Error: go not found in PATH. Install Go 1.26+." >&2
  exit 1
}

mkdir -p "$(dirname "${OUT_PATH}")"

echo "[core] Using $(go version)"
echo "[core] Building ${OUT_PATH} (GOOS=${GOOS_VAL}, GOARCH=${GOARCH}, CGO_ENABLED=${CGO_ENABLED})"

pushd "${CORE_DIR}" >/dev/null
if [[ "${RUN_TESTS}" == "1" ]]; then
  echo "[core] Running go vet & go test..."
  CGO_ENABLED="${CGO_ENABLED}" GOOS="${GOOS_VAL}" GOARCH="${GOARCH}" go vet -tags "${FULL_TAGS}" ./...
  CGO_ENABLED="${CGO_ENABLED}" GOOS="${GOOS_VAL}" GOARCH="${GOARCH}" go test -tags "${FULL_TAGS}" -ldflags "-checklinkname=0" ./...
fi

CGO_ENABLED="${CGO_ENABLED}" GOOS="${GOOS_VAL}" GOARCH="${GOARCH}" \
  go build -v -trimpath -tags "${FULL_TAGS}" -ldflags "${LDFLAGS}" -o "${OUT_PATH}" .
popd >/dev/null

chmod +x "${OUT_PATH}"
echo "[core] Built OK: ${OUT_PATH}"

if [[ "${FETCH_CRONET}" == "1" && "${GOOS_VAL}" == "linux" ]]; then
  CRONET_VER_FILE="${REPO_ROOT}/SOURCE_CODE/core/third_party/sing-box/.github/CRONET_GO_VERSION"
  CRONET_COMMIT="ec9a39c5ba3b4a8d625ede04deaf3c9020afb916"
  if [[ -f "${CRONET_VER_FILE}" ]]; then
    CRONET_COMMIT="$(tr -d '[:space:]' < "${CRONET_VER_FILE}")"
  fi
  CRONET_DEST="$(dirname "${OUT_PATH}")/libcronet.so"
  for CRONET_URL in \
    "https://github.com/parhelia512/cronet-go/raw/ad5810f59b3c/lib/linux_${GOARCH}/libcronet.so" \
    "https://github.com/sagernet/cronet-go/raw/${CRONET_COMMIT}/lib/linux_${GOARCH}/libcronet.so"; do
    echo "[core] Downloading libcronet.so from ${CRONET_URL}..."
    if curl -fsSL "${CRONET_URL}" -o "${CRONET_DEST}" && [[ $(wc -c < "${CRONET_DEST}") -gt 102400 ]]; then
      echo "[core] Saved ${CRONET_DEST}"
      break
    fi
    rm -f "${CRONET_DEST}"
  done
fi
