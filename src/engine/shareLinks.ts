import type { OriginType, ProfileAddress, ProtocolType } from './types';

export interface ParsedShareProfile {
  name: string;
  protocol: ProtocolType;
  host: string;
  port: number;
  country: string;
  groupId: string;
  groupName: string;
  sourceName: string;
  originType: OriginType;
  originDetail: string;
  rawUri: string;
}

export interface ParseShareLinksResult {
  parsed: ParsedShareProfile[];
  invalidLines: Array<{ lineNumber: number; line: string; reason: string }>;
}

const KNOWN_COUNTRIES = [
  'DE',
  'NL',
  'FI',
  'US',
  'GB',
  'UK',
  'SG',
  'JP',
  'CH',
  'FR',
  'SE',
  'CA',
  'TR',
  'PL',
  'AT',
  'CZ',
  'LV',
  'EE',
  'LT',
  'UA',
  'KZ',
  'HK',
  'KR',
  'AE',
  'NO',
  'DK',
  'IT',
  'ES',
];

function decodeBase64Flexible(input: string): string | null {
  const cleaned = input.trim().replace(/-/g, '+').replace(/_/g, '/');
  if (!cleaned || cleaned.length % 4 === 1) return null;
  const padded = cleaned.padEnd(Math.ceil(cleaned.length / 4) * 4, '=');
  try {
    if (typeof Buffer !== 'undefined') {
      return Buffer.from(padded, 'base64').toString('utf-8');
    }
    const bin = atob(padded);
    const bytes = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; i += 1) {
      bytes[i] = bin.charCodeAt(i);
    }
    return new TextDecoder().decode(bytes);
  } catch {
    return null;
  }
}

function encodeBase64Utf8(input: string): string {
  if (typeof Buffer !== 'undefined') {
    return Buffer.from(input, 'utf-8').toString('base64');
  }
  const bytes = new TextEncoder().encode(input);
  let bin = '';
  for (let i = 0; i < bytes.length; i += 1) {
    bin += String.fromCharCode(bytes[i]);
  }
  return btoa(bin);
}

function inferCountry(name: string, host: string): string {
  const flagToCode: Array<[RegExp, string]> = [
    [/🇩🇪|\b(germany|frankfurt|munich|fra|de)\b/i, 'DE'],
    [/🇳🇱|\b(netherlands|amsterdam|rotterdam|ams|nl)\b/i, 'NL'],
    [/🇫🇮|\b(finland|helsinki|hel|fi)\b/i, 'FI'],
    [/🇺🇸|\b(usa|united states|new york|nyc|los angeles|lax|dallas|us)\b/i, 'US'],
    [/🇬🇧|\b(uk|london|britain|gb)\b/i, 'GB'],
    [/🇸🇬|\b(singapore|sgp|sg)\b/i, 'SG'],
    [/🇯🇵|\b(japan|tokyo|osaka|nrt|jp)\b/i, 'JP'],
    [/🇨🇭|\b(switzerland|zurich|zrh|ch)\b/i, 'CH'],
    [/🇫🇷|\b(france|paris|par|fr)\b/i, 'FR'],
    [/🇸🇪|\b(sweden|stockholm|sto|se)\b/i, 'SE'],
    [/🇨🇦|\b(canada|toronto|montreal|ca)\b/i, 'CA'],
    [/🇹🇷|\b(turkey|istanbul|tr)\b/i, 'TR'],
    [/🇵🇱|\b(poland|warsaw|pl)\b/i, 'PL'],
    [/🇦🇹|\b(austria|vienna|at)\b/i, 'AT'],
    [/🇭🇰|\b(hong kong|hk)\b/i, 'HK'],
  ];

  const haystack = `${name} ${host}`;
  for (const [re, code] of flagToCode) {
    if (re.test(haystack)) return code;
  }

  const hostTld = host.split('.').pop()?.toUpperCase() ?? '';
  if (KNOWN_COUNTRIES.includes(hostTld)) {
    return hostTld === 'UK' ? 'GB' : hostTld;
  }
  return 'XX';
}

function safeDecode(raw: string): string {
  try {
    return decodeURIComponent(raw);
  } catch {
    return raw;
  }
}

function parseUrlBasedLine(
  line: string,
  protocol: ProtocolType,
  defaults: { groupId: string; groupName: string; sourceName: string; originType: OriginType },
): ParsedShareProfile | null {
  // Strip custom scheme so URL parser handles IPv6/host/port/query/hash safely
  const schemeIdx = line.indexOf('://');
  if (schemeIdx < 0) return null;
  const normalized = `http://${line.slice(schemeIdx + 3)}`;
  let parsed: URL;
  try {
    parsed = new URL(normalized);
  } catch {
    return null;
  }
  const host = parsed.hostname.replace(/^\[|\]$/g, '').trim();
  const port = Number(parsed.port || '443');
  if (!host || !Number.isInteger(port) || port < 1 || port > 65535) {
    return null;
  }
  const remark = safeDecode(parsed.hash.replace(/^#/, '')).trim();
  const protoLabel = protocol === 'hysteria2' ? 'Hy2' : protocol.toUpperCase();
  const name = remark || `${host}:${port} · ${protoLabel}`;
  return {
    name,
    protocol,
    host,
    port,
    country: inferCountry(name, host),
    groupId: defaults.groupId,
    groupName: defaults.groupName,
    sourceName: defaults.sourceName,
    originType: defaults.originType,
    originDetail: `Импорт ${protocol.toUpperCase()} URI`,
    rawUri: line,
  };
}

function parseVmessLine(
  line: string,
  defaults: { groupId: string; groupName: string; sourceName: string; originType: OriginType },
): ParsedShareProfile | null {
  const body = line.slice('vmess://'.length).trim();
  const decoded = decodeBase64Flexible(body);
  if (!decoded) return null;
  try {
    const obj = JSON.parse(decoded) as Record<string, unknown>;
    const host = String(obj.add ?? obj.host ?? '').trim();
    const port = Number(obj.port ?? 443);
    if (!host || !Number.isInteger(port) || port < 1 || port > 65535) {
      return null;
    }
    const name = String(obj.ps ?? '').trim() || `${host}:${port} · VMess`;
    return {
      name,
      protocol: 'vmess',
      host,
      port,
      country: inferCountry(name, host),
      groupId: defaults.groupId,
      groupName: defaults.groupName,
      sourceName: defaults.sourceName,
      originType: defaults.originType,
      originDetail: 'Импорт VMess JSON URI',
      rawUri: line,
    };
  } catch {
    return null;
  }
}

function parseShadowsocksLine(
  line: string,
  defaults: { groupId: string; groupName: string; sourceName: string; originType: OriginType },
): ParsedShareProfile | null {
  const hashIdx = line.indexOf('#');
  const remark = hashIdx >= 0 ? safeDecode(line.slice(hashIdx + 1)).trim() : '';
  const main = (hashIdx >= 0 ? line.slice(0, hashIdx) : line).slice('ss://'.length).trim();

  if (main.includes('@')) {
    return parseUrlBasedLine(line, 'shadowsocks', defaults);
  }

  // Legacy ss://base64(method:password@host:port)#remark
  const withoutQuery = main.split('?')[0];
  const decoded = decodeBase64Flexible(withoutQuery);
  if (!decoded || !decoded.includes('@')) return null;
  const hostPortPart = decoded.slice(decoded.lastIndexOf('@') + 1);
  return parseUrlBasedLine(
    `ss://user@${hostPortPart}${remark ? `#${encodeURIComponent(remark)}` : ''}`,
    'shadowsocks',
    defaults,
  );
}

function expandSubscriptionLines(rawText: string): string[] {
  const trimmed = rawText.trim();
  if (!trimmed) return [];
  if (
    !trimmed.includes('://') &&
    !/\s/.test(trimmed) &&
    trimmed.length >= 16
  ) {
    const decoded = decodeBase64Flexible(trimmed);
    if (decoded && decoded.includes('://')) {
      return decoded
        .split(/\r?\n/)
        .map((l) => l.trim())
        .filter((l) => l && !l.startsWith('#'));
    }
  }
  return trimmed
    .split(/\r?\n/)
    .map((l) => l.trim())
    .filter((l) => l && !l.startsWith('#'));
}

export function parseShareLinks(
  rawText: string,
  options?: {
    groupId?: string;
    groupName?: string;
    sourceName?: string;
    originType?: OriginType;
  },
): ParseShareLinksResult {
  const defaults = {
    groupId: options?.groupId?.trim() || 'grp-import',
    groupName: options?.groupName?.trim() || 'Импортированные',
    sourceName: options?.sourceName?.trim() || 'Пакетный импорт',
    originType: options?.originType ?? ('import' as OriginType),
  };

  const lines = expandSubscriptionLines(rawText);
  const parsed: ParsedShareProfile[] = [];
  const invalidLines: Array<{ lineNumber: number; line: string; reason: string }> = [];

  lines.forEach((line, idx) => {
    const lineNumber = idx + 1;
    const lower = line.toLowerCase();
    let item: ParsedShareProfile | null = null;

    if (lower.startsWith('vless://')) {
      item = parseUrlBasedLine(line, 'vless', defaults);
    } else if (lower.startsWith('trojan://')) {
      item = parseUrlBasedLine(line, 'trojan', defaults);
    } else if (lower.startsWith('hysteria2://') || lower.startsWith('hy2://')) {
      item = parseUrlBasedLine(line, 'hysteria2', defaults);
    } else if (lower.startsWith('tuic://')) {
      item = parseUrlBasedLine(line, 'tuic', defaults);
    } else if (lower.startsWith('vmess://')) {
      item = parseVmessLine(line, defaults);
    } else if (lower.startsWith('ss://')) {
      item = parseShadowsocksLine(line, defaults);
    } else {
      invalidLines.push({
        lineNumber,
        line: line.slice(0, 80),
        reason: 'Неподдерживаемая схема (ожидается vless/trojan/hy2/vmess/ss/tuic)',
      });
      return;
    }

    if (!item) {
      invalidLines.push({
        lineNumber,
        line: line.slice(0, 80),
        reason: 'Некорректный формат хоста, порта или Base64',
      });
      return;
    }

    parsed.push(item);
  });

  return { parsed, invalidLines };
}

export function profileToShareUri(profile: ProfileAddress): string {
  if (profile.rawUri) return profile.rawUri;
  const tag = encodeURIComponent(profile.name);
  const host = profile.host.includes(':') ? `[${profile.host}]` : profile.host;
  if (profile.protocol === 'vmess') {
    const payload = JSON.stringify({
      v: '2',
      ps: profile.name,
      add: profile.host,
      port: String(profile.port),
      id: '00000000-0000-0000-0000-000000000000',
      aid: '0',
      net: 'tcp',
      tls: profile.port === 443 ? 'tls' : '',
    });
    return `vmess://${encodeBase64Utf8(payload)}`;
  }
  if (profile.protocol === 'shadowsocks') {
    const creds = encodeBase64Utf8('aes-256-gcm:phantom');
    return `ss://${creds}@${host}:${profile.port}#${tag}`;
  }
  if (profile.protocol === 'hysteria2') {
    return `hysteria2://phantom@${host}:${profile.port}#${tag}`;
  }
  if (profile.protocol === 'tuic') {
    return `tuic://00000000-0000-0000-0000-000000000000:phantom@${host}:${profile.port}#${tag}`;
  }
  if (profile.protocol === 'trojan') {
    return `trojan://phantom@${host}:${profile.port}#${tag}`;
  }
  return `vless://00000000-0000-0000-0000-000000000000@${host}:${profile.port}#${tag}`;
}

export function exportProfilesToShareLinks(profiles: ProfileAddress[]): string {
  return profiles.map((p) => profileToShareUri(p)).join('\n');
}

export function exportProfilesToJson(profiles: ProfileAddress[]): string {
  const outbounds = profiles.map((p) => ({
    tag: p.name,
    type: p.protocol,
    server: p.host,
    server_port: p.port,
    meta: {
      country: p.country,
      group: p.groupName,
      source: p.sourceName,
      latencyMs: p.latencyMs,
      downloadMbps: p.downloadMbps,
      uploadMbps: p.uploadMbps,
    },
  }));
  return JSON.stringify(outbounds, null, 2);
}
