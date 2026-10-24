#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
PHANTOM code review 2026-10-24 — repro: PC share-link export vs phone parser.

Метод: построчная транслитерация (grade-B) чистой логики:
  Телефон (Kotlin):  SOURCE_CODE/mobile/config/.../parse/{LinkParser,VmessParser,
                     WireGuardParser,Hysteria2Parser,ShadowsocksParser,TuicParser}.kt
                     + gen/Outbounds.kt (решение о выпуске obfs)
  ПК (C++/Qt):       SOURCE_CODE/pc/src/configs/outbounds/{vmess,wireguard,hysteria,
                     shadowsocks,tuic}.cpp :: ExportToLink
                     + common/TLS.cpp :: TLS::ParseFromLink (цепочка replace)
Коммит: ae04af3e10f3f9bec4d4b4893584c1e241bd415f

Каждый кейс показывает ссылку, которую генерирует ПК, и результат её разбора
парсером телефона. Ожидаемый «правильный» результат — полная совместимость
PC -> phone (bundle/LAN-синхронизация переносят именно ссылки).

Запуск: python3 repro_parsers.py ; код выхода 0 = все БАГИ воспроизведены
(т.е. расхождения присутствуют в коде на указанном коммите).
"""
import base64
import ipaddress
import json
import re
import urllib.parse

FAILED = []   # кейсы, где баг НЕ воспроизвёлся (значит, уже исправлено)
OK = []


def report(bug_id, title, reproduced, detail):
    (OK if reproduced else FAILED).append(bug_id)
    mark = "BUG REPRODUCED" if reproduced else "not reproduced"
    print(f"[{bug_id}] {title}\n    -> {mark}: {detail}\n")


# --------------------------------------------------------------------------
# Телефон: LinkParser.kt (транслитерация)
# --------------------------------------------------------------------------
def decode_base64(s):
    core = s.rstrip('=').replace('-', '+').replace('_', '/')
    if not core:
        return None
    padded = core + '=' * ((4 - len(core) % 4) % 4)
    try:
        return base64.b64decode(padded, validate=True).decode('utf-8')
    except Exception:
        return None


_BAD_PCT = re.compile(r'%(?![0-9A-Fa-f]{2})')


def percent_decode(s):
    # LinkParser.kt:214-219: URLDecoder.decode(s.replace("+","%2B")) , при ошибке — исходная строка
    # URLDecoder бросает IllegalArgumentException на битых %XX — тогда возвращается исходник.
    if _BAD_PCT.search(s):
        return s
    try:
        return urllib.parse.unquote(s.replace('+', '%2B'), encoding='utf-8', errors='strict')
    except (UnicodeDecodeError, ValueError):
        return s


def parse_port(value):
    try:
        v = int(value, 10)
    except ValueError:
        return None
    return v if 1 <= v <= 65535 else None


def to_int_or_null(value):
    try:
        return int(value.strip(), 10) if False else int(value, 10)
    except (ValueError, AttributeError):
        return None


def is_ipv6_literal(value):
    if ':' not in value:
        return False
    try:
        return isinstance(ipaddress.ip_address(value), ipaddress.IPv6Address)
    except ValueError:
        return False


def parse_url(link):
    """LinkParser.kt:123-192 parseUrl."""
    sep = link.find('://')
    if sep < 0:
        return None
    scheme = link[:sep].lower()
    rest = link[sep + 3:]

    fragment = percent_decode(rest.split('#', 1)[1]) if '#' in rest else None
    rest = rest.split('#', 1)[0]

    raw_query = rest.split('?', 1)[1] if '?' in rest else ''
    rest = rest.split('?', 1)[0]

    authority = rest.split('/', 1)[0]

    at = authority.rfind('@')
    userinfo = authority[:at] if at >= 0 else ''
    host_port = authority[at + 1:] if at >= 0 else authority

    username, password = '', None
    if userinfo:
        colon = userinfo.find(':')
        if colon >= 0:
            username = percent_decode(userinfo[:colon])
            password = percent_decode(userinfo[colon + 1:])
        else:
            username = percent_decode(userinfo)

    host, port = host_port, None
    if host.startswith('['):
        end = host.find(']')
        if end <= 1:
            return None
        after = host[end + 1:]
        host = host[1:end]
        if not is_ipv6_literal(host):
            return None
        if after:
            if not after.startswith(':'):
                return None
            port = parse_port(after[1:])
            if port is None:
                return None
    else:
        colon = host.rfind(':')
        if colon >= 0:
            if host.find(':') != colon:
                return None
            port = parse_port(host[colon + 1:])
            if port is None:
                return None
            host = host[:colon]
    if not host or '[' in host or ']' in host or any(c.isspace() for c in host):
        return None

    query = {}
    if raw_query:
        for pair in raw_query.split('&'):
            if not pair:
                continue
            eq = pair.find('=')
            key = percent_decode(pair[:eq] if eq >= 0 else pair)
            val = percent_decode(pair[eq + 1:] if eq >= 0 else '')
            if key not in query:
                query[key] = val
    return dict(scheme=scheme, username=username, password=password,
                host=host, port=port, query=query, fragment=fragment)


def phone_vmess(link):
    """VmessParser.kt:12-52."""
    if not link.lower().startswith('vmess://'):
        return None
    payload = link[len('vmess://'):].split('#', 1)[0]
    decoded = decode_base64(payload)
    if decoded is None:
        return None
    try:
        obj = json.loads(decoded)
        if not isinstance(obj, dict):
            return None
    except Exception:
        return None

    def field(k):
        v = obj.get(k)
        v = None if v is None else str(v)
        return v if v else None

    uuid = field('id') or None
    addr = field('add') or None
    p = field('port')
    port = to_int_or_null(p) if p else None
    if not uuid or not addr or port is None or not (1 <= port <= 65535):
        return None
    return dict(protocol='vmess', address=addr, port=port, uuid=uuid)


def phone_wireguard(link):
    """WireGuardParser.kt:9-44."""
    u = parse_url(link)
    if u is None or u['scheme'] != 'wireguard' or not u['host']:
        return None
    q = u['query']
    priv = q.get('private_key') or None
    peer = q.get('public_key') or q.get('peer_public_key') or None
    if not priv or not peer:
        return None
    local = [x.strip() for x in q['address'].split(',') if x.strip()] if 'address' in q else []
    reserved = []
    if 'reserved' in q:
        for item in q['reserved'].split(','):
            v = to_int_or_null(item.strip())
            if v is not None:
                reserved.append(v)
    return dict(protocol='wireguard', address=u['host'], port=u['port'] or 51820,
                private_key=priv, peer_public_key=peer,
                local_address=local, reserved=reserved)


def phone_hysteria2(link):
    """Hysteria2Parser.kt:9-30 + Outbounds.kt:53-56 (obfs выпускается только при type)."""
    u = parse_url(link)
    if u is None or u['scheme'] not in ('hysteria2', 'hy2'):
        return None
    password = f"{u['username']}:{u['password']}" if u['password'] else u['username']
    if not password or not u['host']:
        return None
    h = dict(obfs_type=u['query'].get('obfs') or None,
             obfs_password=u['query'].get('obfs-password') or None,
             up_mbps=None, down_mbps=None, server_ports=None)  # парсер их не читает
    # Outbounds.kt:53  if (!h.obfsType.isNullOrEmpty()) put("obfs", ...)
    generated_obfs = {'type': h['obfs_type'], 'password': h['obfs_password'] or ''} if h['obfs_type'] else None
    return dict(protocol='hysteria2', address=u['host'], port=u['port'] or 443,
                password=password, hysteria=h, generated_obfs=generated_obfs)


def phone_shadowsocks(link):
    """ShadowsocksParser.kt:9-39. plugin/uot/legacy — не читаются."""
    u = parse_url(link)
    if u is None or u['scheme'] != 'ss':
        return None
    if not u['password']:
        dec = decode_base64(u['username'])
        if dec is None or ':' not in dec:
            return None
        method, password = dec.split(':', 1)
    else:
        method, password = u['username'], u['password']
    if not u['host'] or not method or not password:
        return None
    return dict(protocol='shadowsocks', address=u['host'], port=u['port'] or 8388,
                method=method, password=password,
                dropped_query={k: v for k, v in u['query'].items()})


def phone_tuic(link):
    """TuicParser.kt:9-30. zero_rtt/heartbeat/udp_over_stream/alpn/insecure — не читаются."""
    u = parse_url(link)
    if u is None or u['scheme'] != 'tuic' or not u['username'] or not u['host']:
        return None
    return dict(protocol='tuic', address=u['host'], port=u['port'] or 443,
                uuid=u['username'], password=u['password'] or '',
                congestion=u['query'].get('congestion_control') or None,
                udp_relay_mode=u['query'].get('udp_relay_mode') or None,
                tls_insecure=False, tls_alpn=[],
                dropped_query={k: v for k, v in u['query'].items()
                               if k not in ('congestion_control', 'udp_relay_mode', 'sni')})


def phone_parse(link):
    """LinkParser.kt:24-47."""
    trimmed = link.strip()
    if not trimmed:
        return ('failed', 'empty link')
    scheme = trimmed.split('://', 1)[0].lower() if '://' in trimmed else ''
    if not scheme:
        return ('failed', 'no scheme')
    fn = {'vmess': phone_vmess, 'wireguard': phone_wireguard,
          'hysteria2': phone_hysteria2, 'hy2': phone_hysteria2,
          'ss': phone_shadowsocks, 'tuic': phone_tuic}.get(scheme)
    spec = fn(trimmed) if fn else None
    if spec is None:
        return ('failed', f'unsupported or malformed {scheme} link')
    return ('ok', spec)


# --------------------------------------------------------------------------
# ПК: ExportToLink (транслитерация существенных частей; QUrl FullyEncoded
# аппроксимирован urllib.parse.quote — для тестовых значений эквивалентно)
# --------------------------------------------------------------------------
def qenc(s):
    return urllib.parse.quote(str(s), safe='')


def pc_vmess_link():
    # vmess.cpp:104-129 — URL-форма, НЕ base64-JSON
    return ('vmess://b831381d-6324-4d53-ad4f-8cda48b30811@vmess.example.com:443'
            '?encryption=auto&security=tls&sni=vmess.example.com&type=ws&path=%2Fws'
            '&packetEncoding=none#PC%20VMess')


def pc_wireguard_link():
    # wireguard.cpp:236-287: scheme "wg", local_address через '-', reserved через '-'
    priv = 'aGVsbG9Xb3JsZEhlbGxvV29ybGRIZWxsb1dvcmxkSGVsbG89'  # 44-симв. base64
    pub = 'aGVsbG9Xb3JsZEhlbGxvV29ybGRIZWxsb1dvcmxkSGVsbG88'
    local = '-'.join(['10.0.0.2/32', 'fd00::2/128'])          # join("-")
    reserved = '-'.join(['0', '0', '0'])                        # WARP: все три байта 0
    return (f'wg://engage.cloudflareclient.com:2408?private_key={qenc(priv)}'
            f'&local_address={qenc(local)}&public_key={qenc(pub)}&reserved={reserved}#WARP')


def pc_hysteria2_obfs_link():
    # hysteria.cpp:211-224: password как userinfo, ТОЛЬКО obfs-password, без obfs=
    return ('hysteria2://secret@hy2.example.com:443'
            '?obfs-password=obfspass&sni=hy2.example.com&upmbps=50&downmbps=100#Hy2-obfs')


def pc_hysteria2_hopping_link():
    # hysteria.cpp:237-248: диапазон вставляется в authority как :20000-30000
    return 'hysteria2://secret@hy2.example.com:20000-30000?sni=hy2.example.com#Hy2-hop'


def pc_ss_plugin_link():
    # shadowsocks.cpp:115-147: base64url(method:password) + ?plugin=...&uot=1
    ui = base64.urlsafe_b64encode(b'aes-256-gcm:sspass').decode().rstrip('=')
    plugin = qenc(qenc('v2ray-plugin;mode=websocket'))
    return f'ss://{ui}@ss.example.com:8388?plugin={plugin}&uot=1#SS-plugin'


def pc_tuic_link():
    # tuic.cpp:65-87 + TLS ExportToLink: alpn/insecure
    return ('tuic://b831381d-6324-4d53-ad4f-8cda48b30811:tuicpass@tuic.example.com:443'
            '?congestion_control=bbr&udp_over_stream=true&zero_rtt_handshake=true'
            '&heartbeat=10s&security=tls&sni=tuic.example.com&alpn=h3&allowInsecure=1#TUIC')


def pc_parse_wg_reserved(raw):
    # wireguard.cpp:20-27 Peer::ParseFromLink: split "-"; if (val > 0) append
    out = []
    for item in raw.split('-'):
        v = to_int_or_null(item) or 0
        if v > 0:
            out.append(v)
    return out


def pc_tls_enabled(security_value):
    # TLS.cpp:195-202 — QString::replace (подстрoka, последовательно)
    s = security_value
    s = s.replace('reality', 'tls').replace('none', '').replace('0', '') \
         .replace('false', 'tls').replace('1', 'tls').replace('true', 'tls')
    return s == 'tls'


def phone_tls(security_value):
    # LinkParser.kt:227-230 tlsFromQuery
    sec = security_value or ''
    if sec == '' or sec in ('none', '0', 'false'):
        return None
    return 'reality' if sec == 'reality' else 'tls'


def pc_insecure(query):
    # TLS.cpp:206-208
    val = False
    for k in ('allowInsecure', 'allow_insecure', 'insecure'):
        if k in query:
            val = query[k].replace('1', 'true') == 'true'
    return val


def phone_insecure(query):
    # LinkParser.kt:233-234
    return query.get('allowInsecure') in ('true', '1') or \
        query.get('allow_insecure') == 'true' or query.get('insecure') == 'true'


# --------------------------------------------------------------------------
# Кейсы
# --------------------------------------------------------------------------
def main():
    # BUG-X01: VMess ПК->телефон полностью неработоспособен
    link = pc_vmess_link()
    st, res = phone_parse(link)
    report('BUG-X01', 'VMess: ПК экспортирует URL-форму, телефон понимает только base64-JSON',
           st == 'failed', f'phone: {st} ({res}); link={link[:70]}...')

    # BUG-X02: WireGuard ПК->телефон: схема wg:// не поддерживается
    link = pc_wireguard_link()
    st, res = phone_parse(link)
    report('BUG-X02', "WireGuard: схема 'wg://' не распознаётся телефоном (ждёт 'wireguard://')",
           st == 'failed', f'phone: {st} ({res})')

    # BUG-X03: даже со схемой wireguard:// ключ и разделители не совпадают
    fixed = link.replace('wg://', 'wireguard://', 1)
    st, res = phone_parse(fixed)
    lost = st == 'ok' and res.get('local_address') == [] and res.get('reserved') == []
    report('BUG-X03', "WireGuard: 'local_address' через '-' != 'address' через ','; reserved '-' != ','",
           lost, f'phone spec: local_address={res.get("local_address") if st=="ok" else res}, '
                 f'reserved={res.get("reserved") if st=="ok" else "-"} (ожидалось 2 адреса и [0,0,0])')

    # BUG-X04: Hy2 obfs теряется (парсится, но в конфиг не попадает — молча)
    link = pc_hysteria2_obfs_link()
    st, res = phone_parse(link)
    repro = st == 'ok' and res['generated_obfs'] is None and res['hysteria']['obfs_password'] == 'obfspass'
    report('BUG-X04', 'Hysteria2 obfs: ПК пишет только obfs-password (без obfs=salamander) — телефон строит конфиг без obfs',
           repro, f"obfs_type={res['hysteria']['obfs_type']!r}, generated outbound obfs={res['generated_obfs']!r}; "
                  f"up/down mbps тоже не читаются: {res['hysteria']['up_mbps']}/{res['hysteria']['down_mbps']}")

    # BUG-X05: Hy2 port-hopping не парсится телефоном
    link = pc_hysteria2_hopping_link()
    st, res = phone_parse(link)
    report('BUG-X05', 'Hysteria2 port-hopping (:20000-30000): parseUrl отклоняет ссылку целиком',
           st == 'failed', f'phone: {st} ({res})')

    # BUG-X06: SS plugin/uot молча отбрасываются телефоном
    link = pc_ss_plugin_link()
    st, res = phone_parse(link)
    repro = st == 'ok' and 'plugin' in res.get('dropped_query', {})
    report('BUG-X06', 'Shadowsocks: plugin и uot телефона игнорируются — соединение строится без плагина',
           repro, f"dropped query keys: {sorted(res.get('dropped_query', {}).keys())}")

    # BUG-X07: TUIC: zero_rtt/heartbeat/udp_over_stream/alpn/insecure отбрасываются
    link = pc_tuic_link()
    st, res = phone_parse(link)
    repro = st == 'ok' and 'zero_rtt_handshake' in res['dropped_query'] and res['tls_insecure'] is False
    report('BUG-X07', 'TUIC: zero_rtt_handshake/heartbeat/udp_over_stream/alpn/allowInsecure не импортируются телефоном',
           repro, f"dropped: {sorted(res['dropped_query'].keys())}; tls.insecure={res['tls_insecure']}")

    # BUG-X08: security=false включает TLS на ПК и отключает на телефоне
    pc_on = pc_tls_enabled('false')
    ph = phone_tls('false')
    report('BUG-X08', "TLS: 'security=false' -> ПК: TLS ВКЛ, телефон: TLS нет",
           pc_on is True and ph is None, f'PC enabled={pc_on}, phone={ph}')

    # BUG-X09: insecure=1 расходится
    pc_i = pc_insecure({'insecure': '1'})
    ph_i = phone_insecure({'insecure': '1'})
    report('BUG-X09', "TLS: 'insecure=1' -> ПК: true, телефон: false",
           pc_i is True and ph_i is False, f'PC={pc_i}, phone={ph_i}')

    # BUG-X10: ПК теряет reserved=0 (внутри-ПК круговая поездка + импорт телефонной ссылки)
    pc_rt = pc_parse_wg_reserved('0-5-0')       # экспорт [0,5,0] -> повторный импорт
    phone_rt_link = 'wireguard://h:51820?private_key=K&public_key=P&address=10.0.0.2/32&reserved=0,5,0'
    u = parse_url(phone_rt_link)
    pc_from_phone = pc_parse_wg_reserved(u['query']['reserved'])
    report('BUG-X10', 'WireGuard reserved: ПК отбрасывает байты == 0 (val > 0) — WARP [0,0,0] и пр. теряются',
           pc_rt == [5] and pc_from_phone == [],
           f'PC round-trip [0,5,0]->{pc_rt}; phone reserved=0,5,0 -> PC {pc_from_phone}')

    print('=' * 60)
    print(f'Воспроизведено: {len(OK)}/10; не воспроизведено: {FAILED or "нет"}')
    return 0 if not FAILED else 1


if __name__ == '__main__':
    raise SystemExit(main())
