#!/usr/bin/env python3
"""Qt parity probe for PHANTOM's link parsers (N6, N7).

Why this exists: `pc/src/configs/outbounds/wireguard.cpp` cannot be compiled here (no Qt
dev headers), but every library call it makes is QtCore — `QUrl::host/port`,
`QUrlQuery::hasQueryItem/queryItemValue`, `QString::split/toInt`. PySide6 ships the same
QtCore, so those calls are *measured* here and the surrounding five lines are ported by
hand from the C++.

Install (PyPI, no root needed):

    pip install --break-system-packages PySide6-Essentials

Run:

    python3 tools/verify/qt/link_parse.py            # print the measurements
    python3 tools/verify/qt/link_parse.py --check    # exit 1 if PHANTOM's code changed

`--check` pins the *current* (defective) behaviour: it fails once N6/N7 are fixed, which
is the signal to update this file together with the cards. This probe is deliberately not
part of tools/verify/run_all.py — the reference harness must not depend on a 150 MB wheel.
"""

from __future__ import annotations

import re
import sys

from PySide6 import __version__ as pyside_version
from PySide6.QtCore import QUrl, QUrlQuery, qVersion

# Synthetic keys with the characters that matter; never a real credential.
KEY = "aB3+dE6/gH9+jK2=lM5+nO8/pQ1=sR4="
PUB = "bmXOC+F1FxEMF9dyiK2H5/1SUtzH0JuVo51h2wPfgyo="
V4 = "172.16.0.2/32"
V6 = "2606:4700:110:8771:6470:fff8:8dd6:bcc9/128"


def to_int(s: str) -> int:
    """`QString::toInt()`: the whole string must be an integer, otherwise 0."""
    s = s.strip()
    if not re.fullmatch(r"[+-]?\d+", s):
        return 0
    v = int(s)
    return v if -2**31 <= v < 2**31 else 0


def pc_parse(link: str) -> dict:
    """`Peer::ParseFromLink` (wireguard.cpp:11-34) + `wireguard::ParseFromLink` (:167-199)."""
    url = QUrl(link)
    if not url.isValid():
        return {"isValid": False}
    q = QUrlQuery(url.query())
    item = lambda k: q.queryItemValue(k) if q.hasQueryItem(k) else None  # noqa: E731

    reserved = []
    if item("reserved"):
        for part in item("reserved").split("-"):
            if to_int(part) > 0:
                reserved.append(to_int(part))

    return {
        "isValid": True,
        "scheme": url.scheme(),
        "host": url.host(),
        "port": url.port(),
        "private_key": item("private_key"),
        "public_key": item("public_key") or item("peer_public_key"),
        "reserved_raw": item("reserved"),
        "reserved": reserved,
        "address": (item("local_address") or "").split("-") if item("local_address") else [],
        "address_param": item("address"),
    }


def pc_export(host: str, port: int, name: str, private_key: str,
              local_address: list[str], public_key: str) -> QUrl:
    """`wireguard::ExportToLink` (:236-248): QUrl + QUrlQuery, serialised by toString()."""
    url, query = QUrl(), QUrlQuery()
    url.setScheme("wg")
    url.setHost(host)
    url.setPort(port)
    if name:
        url.setFragment(name)
    query.addQueryItem("private_key", private_key)
    if local_address:
        query.addQueryItem("local_address", "-".join(local_address))
    query.addQueryItem("public_key", public_key)
    url.setQuery(query)
    return url


def roundtrip() -> tuple[str, dict]:
    url = pc_export("8.6.112.239", 968, "warp", KEY, [V4, V6], PUB)
    text = url.toString()
    return text, pc_parse(text)


def dialect_cases() -> list[tuple[str, str, dict]]:
    base = f"private_key={KEY}&public_key={PUB}"
    return [
        ("reserved comma (WARP style)", f"wg://h:968?{base}&reserved=1,2,3", {"reserved": [1, 2, 3]}),
        ("reserved dash, zero byte", f"wg://h:968?{base}&reserved=0-1-2", {"reserved": [0, 1, 2]}),
        ("address= dialect", f"wireguard://h:968?{base}&address={V4},{V6}", {"address": [V4, V6]}),
        ("no port", f"wg://h?{base}&local_address={V4}", {"port": 51820}),
    ]


def decode_cases() -> list[tuple[str, str, str, bool]]:
    """(label, encoded value, expected decoded value, PrettyDecoded breaks it)."""
    return [
        ("base64 key", "aB3%2BdE6%2FgH9%2BjK2%3DlM5%2BnO8%2FpQ1%3DsR4%3D", KEY, True),
        ("password with @ +", "p%40ss%2Bword", "p@ss+word", True),
        ("percent sign", "100%25real", "100%real", True),
        ("colon and at", "a%3Ab%40c", "a:b@c", True),
        # these two are decoded even in PrettyDecoded — recorded so the table is not a
        # one-sided list of failures
        ("space", "two%20words", "two words", False),
        ("cyrillic", "%D0%BF%D1%80%D0%B8%D0%B2%D0%B5%D1%82", "привет", False),
    ]


def main() -> int:
    check = "--check" in sys.argv
    bad: list[str] = []

    text, back = roundtrip()
    print(f"Qt {qVersion()} (PySide6 {pyside_version}) export -> import round-trip")
    print(f"  exported: {text}")
    print(f"  key survives: {back['private_key'] == KEY}")
    if back["private_key"] != KEY:
        bad.append("round-trip damages the key")

    print("\nForeign dialects read with PC semantics (N6):")
    for label, link, expected in dialect_cases():
        got = pc_parse(link)
        for field, want in expected.items():
            ok = got[field] == want
            flag = "ok " if ok else "DEFECT"
            print(f"  {flag} {label:28} {field}: want {want!r}, got {got[field]!r}")
            if check and ok:
                bad.append(f"{label}: {field} already parses correctly — update card N6")

    print("\nqueryItemValue decoding (N7):")
    print(f"  {'value':52} {'default (PrettyDecoded)':40} {'FullyDecoded':40}")
    for label, enc, want, pretty_broken in decode_cases():
        u = QUrl(f"wg://h:1?k={enc}")
        q = QUrlQuery(u.query())
        pretty = q.queryItemValue("k")
        full = q.queryItemValue("k", QUrl.ComponentFormattingOption.FullyDecoded)
        print(f"  {label:12} {enc:40} {pretty:40} {full:40}")
        if check:
            if pretty_broken and pretty == want:
                bad.append(f"{label}: PrettyDecoded already correct — update card N7")
            if not pretty_broken and pretty != want:
                bad.append(f"{label}: PrettyDecoded unexpectedly damages the value")
            if full != want:
                bad.append(f"{label}: FullyDecoded does not restore the value")

    if check and bad:
        print("\nCHECK FAILED:")
        for line in bad:
            print(f"  - {line}")
        return 1
    print("\nmeasurements printed" + (" / nothing to update" if check else ""))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
