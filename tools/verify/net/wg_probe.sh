#!/bin/sh
# WireGuard endpoint probe — meant to run on a host with open UDP egress.
#
#   tools/verify/net/wg_probe.sh '<wg://... | wireguard://...>' [--conf-only] [--show-secret]
#
# Why here and not in the sandbox: UDP egress is closed there (measured), so the only way to
# answer "does this endpoint answer a handshake" is to run it where UDP works. This script uses
# wg-quick, i.e. the reference implementation — no hand-written crypto in the verdict path.
#
# Verdict lines (machine-readable):
#   parse:      ok | <reason>
#   endpoint:   <host>:<port>
#   handshake:  yes | no
#   tunnel:     yes | no        (curl through the tunnel reached the tracer)
#   warp:       on | off | unknown
# Exit: 0 = handshake and tunnel, 2 = no handshake, 3 = handshake but no tunnel,
#       4 = usage/tooling, 5 = link rejected.
set -u

LINK=""
CONF_ONLY=0
SHOW_SECRET=0
for arg in "$@"; do
    case "$arg" in
        --conf-only)   CONF_ONLY=1 ;;
        --show-secret) SHOW_SECRET=1 ;;
        -h|--help)     sed -n '2,16p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *)             LINK="$arg" ;;
    esac
done
[ -n "$LINK" ] || { echo "usage: $0 '<wg://...>' [--conf-only] [--show-secret]" >&2; exit 4; }

# --- parse the link (no secrets printed unless asked) ---------------------------------------
PARSED=$(python3 - "$LINK" <<'PY'
import base64, sys
from urllib.parse import unquote

link = sys.argv[1].strip()
if "://" not in link:
    print("parse\tno scheme"); sys.exit(0)
scheme, rest = link.split("://", 1)
scheme = scheme.lower()
if scheme not in ("wg", "wireguard"):
    print(f"parse\tunsupported scheme '{scheme}'"); sys.exit(0)
rest, _, fragment = rest.partition("#")
target, _, query = rest.partition("?")
if target.startswith("["):          # [v6]:port
    host, _, tail = target[1:].partition("]")
    port = tail.lstrip(":") or "51820"
else:
    host, _, port = target.rpartition(":")
    if not host:                    # no port given
        host, port = target, "51820"
port = port or "51820"
items = {}
for pair in query.split("&"):
    if not pair:
        continue
    k, _, v = pair.partition("=")
    items.setdefault(k, unquote(v))

def need(key, alias=()):
    for k in (key, *alias):
        if items.get(k):
            return items[k]
    return ""

priv = need("private_key")
peer = need("public_key", ("peer_public_key",))
addr = need("local_address", ("address",))
if not priv or not peer:
    print("parse\tmissing private_key or public_key"); sys.exit(0)
if not addr:
    print("parse\tmissing local_address/address"); sys.exit(0)
addr = ",".join(part for part in addr.replace("-", ",").split(",") if part.strip())
via = []
if items.get("reserved"):
    via.append("reserved=" + items["reserved"])
if items.get("pre_shared_key"):
    via.append("psk")
print("parse\tok")
print(f"endpoint\t{host}:{port}")
print(f"priv\t{priv}")
print(f"pub\t{peer}")
print(f"addr\t{addr}")
print(f"psk\t{need('pre_shared_key')}")
if via:
    print("warn\t" + " ".join(via) + (" — reserved bytes are dropped by wg-quick" if items.get("reserved") else ""))
PY
) || { echo "parse	failed to run python3" >&2; exit 5; }

STATUS=$(printf '%s\n' "$PARSED" | awk -F'\t' '$1=="parse"{print $2}')
[ "$STATUS" = "ok" ] || { echo "parse: ${STATUS:-unknown}" ; exit 5; }

get() { printf '%s\n' "$PARSED" | awk -F'\t' -v k="$1" '$1==k{sub($1 FS,"");print;exit}'; }
HOSTPORT=$(get endpoint)
PRIV=$(get priv)
PUB=$(get pub)
ADDR=$(get addr)
PSK=$(get psk)
HOST=$(printf '%s' "$HOSTPORT" | sed 's/:[^:]*$//')
PORT=$(printf '%s' "$HOSTPORT" | sed 's/.*://')
printf '%s\n' "$PARSED" | awk -F'\t' '$1=="warn"{sub($1 FS,"");print "note: " $0}'
case "$HOST" in
    *:*) ENDPOINT="[$HOST]:$PORT" ;;
    *)   ENDPOINT="$HOST:$PORT" ;;
esac
echo "parse: ok"
echo "endpoint: $ENDPOINT"

CONF=$(mktemp)
chmod 600 "$CONF"
{
    echo "[Interface]"
    echo "PrivateKey = $PRIV"
    echo "Address = $ADDR"
    echo "MTU = 1420"
    echo
    echo "[Peer]"
    echo "PublicKey = $PUB"
    echo "Endpoint = $ENDPOINT"
    echo "AllowedIPs = 0.0.0.0/0, ::/0"
    [ -n "$PSK" ] && echo "PresharedKey = $PSK"
    echo "PersistentKeepalive = 5"
} > "$CONF"

if [ "$CONF_ONLY" = 1 ]; then
    if [ "$SHOW_SECRET" = 1 ]; then cat "$CONF"
    else sed 's/^\(PrivateKey\|PresharedKey\) = .*/\1 = <redacted>/' "$CONF"; fi
    rm -f "$CONF"
    exit 0
fi

command -v wg-quick >/dev/null 2>&1 || { echo "tooling: wg-quick not found (apt install wireguard-tools)" >&2; rm -f "$CONF"; exit 4; }
[ "$(id -u)" = 0 ] || { echo "tooling: needs root for wg-quick (or use --conf-only)" >&2; rm -f "$CONF"; exit 4; }

IFACE="wgprobe$$"
cp "$CONF" "/etc/wireguard/$IFACE.conf" && chmod 600 "/etc/wireguard/$IFACE.conf"
cleanup() { wg-quick down "$IFACE" >/dev/null 2>&1; rm -f "/etc/wireguard/$IFACE.conf" "$CONF"; }
trap cleanup EXIT INT TERM

wg-quick up "$IFACE" >/dev/null 2>&1 || { echo "tunnel: down"; echo "handshake: no"; exit 3; }

HANDSHAKE=no
i=0
while [ $i -lt 20 ]; do
    TS=$(wg show "$IFACE" latest-handshakes 2>/dev/null | awk '{print $2; exit}')
    [ -n "${TS:-}" ] && [ "$TS" != 0 ] && { HANDSHAKE=yes; break; }
    i=$((i + 1)); sleep 0.5
done
echo "handshake: $HANDSHAKE"
[ "$HANDSHAKE" = yes ] || exit 2

TRACE=$(curl -s -m 12 https://www.cloudflare.com/cdn-cgi/trace 2>/dev/null)
if [ -z "$TRACE" ]; then
    echo "tunnel: no"
    exit 3
fi
echo "tunnel: yes"
echo "warp: $(printf '%s\n' "$TRACE" | awk -F= '$1=="warp"{print $2; exit}')"
exit 0
