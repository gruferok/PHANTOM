import assert from 'node:assert/strict';
import test from 'node:test';
import { createEmptyMarkers } from './markersFilterSort';
import {
  exportProfilesToJson,
  exportProfilesToShareLinks,
  parseShareLinks,
} from './shareLinks';
import type { ProfileAddress } from './types';

test('parseShareLinks parses vless, trojan, hy2, vmess, ss, and tuic URIs with country inference', () => {
  const vmessJson = JSON.stringify({
    v: '2',
    ps: 'SG-VMess-01',
    add: 'sg-01.example.net',
    port: '8443',
    id: '11111111-1111-1111-1111-111111111111',
  });
  const vmessB64 = Buffer.from(vmessJson, 'utf-8').toString('base64');
  const ssCreds = Buffer.from('chacha20-ietf-poly1305:secret', 'utf-8').toString('base64');
  const ssLegacy = Buffer.from('aes-128-gcm:pass@pl-02.example.pl:8388', 'utf-8').toString('base64');

  const input = [
    '# comment ignored',
    'vless://11111111-1111-1111-1111-111111111111@de-fra.example.de:443?security=reality#Frankfurt%20DE',
    'trojan://pass123@nl-ams.example.nl:8443#Amsterdam',
    'hy2://auth123@fi-hel.example.fi:443?insecure=0#Helsinki%20Hy2',
    `vmess://${vmessB64}`,
    `ss://${ssCreds}@us-nyc.example.us:8388#NYC%20SS`,
    `ss://${ssLegacy}#Warsaw%20SS`,
    'tuic://uuid123:pass@se-sto.example.se:8443#Stockholm%20TUIC',
    'http://invalid.example.com:80',
    'vless://bad-port@host:99999#Bad',
  ].join('\n');

  const res = parseShareLinks(input, {
    groupId: 'grp-custom',
    groupName: 'Custom Group',
    sourceName: 'Test Feed',
  });

  assert.equal(res.parsed.length, 7);
  assert.equal(res.invalidLines.length, 2);

  assert.equal(res.parsed[0].protocol, 'vless');
  assert.equal(res.parsed[0].country, 'DE');
  assert.equal(res.parsed[0].name, 'Frankfurt DE');

  assert.equal(res.parsed[1].protocol, 'trojan');
  assert.equal(res.parsed[1].country, 'NL');

  assert.equal(res.parsed[2].protocol, 'hysteria2');
  assert.equal(res.parsed[2].country, 'FI');

  assert.equal(res.parsed[3].protocol, 'vmess');
  assert.equal(res.parsed[3].host, 'sg-01.example.net');
  assert.equal(res.parsed[3].port, 8443);
  assert.equal(res.parsed[3].country, 'SG');

  assert.equal(res.parsed[4].protocol, 'shadowsocks');
  assert.equal(res.parsed[4].country, 'US');

  assert.equal(res.parsed[5].protocol, 'shadowsocks');
  assert.equal(res.parsed[5].host, 'pl-02.example.pl');
  assert.equal(res.parsed[5].country, 'PL');

  assert.equal(res.parsed[6].protocol, 'tuic');
  assert.equal(res.parsed[6].country, 'SE');
});

test('parseShareLinks decodes base64 subscription blocks and exports round-trip URIs & JSON', () => {
  const subRaw = [
    'vless://abc@ch-01.example.ch:443#Zurich',
    'trojan://pwd@fr-01.example.fr:443#Paris',
  ].join('\n');
  const b64Sub = Buffer.from(subRaw, 'utf-8').toString('base64');

  const res = parseShareLinks(b64Sub);
  assert.equal(res.parsed.length, 2);
  assert.equal(res.invalidLines.length, 0);

  const profiles: ProfileAddress[] = res.parsed.map((item, idx) => ({
    ...item,
    id: `p-${idx}`,
    latencyMs: 42,
    downloadMbps: 120,
    uploadMbps: 40,
    markers: createEmptyMarkers(),
    updatedAt: new Date().toISOString(),
  }));

  const exportedLinks = exportProfilesToShareLinks(profiles);
  assert.match(exportedLinks, /vless:\/\/abc@ch-01\.example\.ch:443#Zurich/);
  assert.match(exportedLinks, /trojan:\/\/pwd@fr-01\.example\.fr:443#Paris/);

  const exportedJson = JSON.parse(exportProfilesToJson(profiles)) as Array<{
    tag: string;
    type: string;
    server: string;
    server_port: number;
  }>;
  assert.equal(exportedJson.length, 2);
  assert.equal(exportedJson[0].server, 'ch-01.example.ch');
  assert.equal(exportedJson[1].type, 'trojan');
});
