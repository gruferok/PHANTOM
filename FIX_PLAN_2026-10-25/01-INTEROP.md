# A. Стык ПК ↔ телефон: формат ссылок (V-X01…V-X09)

Общий контекст: ПК (`SOURCE_CODE/pc/src/configs/outbounds/*.cpp`) экспортирует ссылки в собственной
query-диалектике Throne, телефон (`SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/parse/*.kt`)
читает подмножество форматов v2rayN/nekoray/SIP002. Каждая карточка ниже закрывает один разрыв.
Все правки этой части опираются на решение **D1** (`README.md` §4): один документ + один корпус фикстур.

**Общая инфраструктура (делается первой, один коммит перед V-X01):**

1. `SOURCE_CODE/testdata/links/interop.tsv` — по строке на кейс:
   `схема<TAB>ссылка<TAB>ожидаемый JSON ServerSpec`. 40+ строк: по 2–4 на каждый протокол, включая legacy-формы.
2. `SOURCE_CODE/pc/tests/LinkInteropTest.cpp` — читает `testdata/links/interop.tsv`, парсит через
   `Configs::ProfilesRepo::NewProfile(...)->ParseFromLink()` и сравнивает нормализованный JSON.
3. `SOURCE_CODE/mobile/config/src/test/kotlin/app/phantom/config/parse/LinkInteropCorpusTest.kt` — тот же
   файл, `LinkParser.parse(link)` → `Json.encodeToString(spec)`.
4. `DOCUMENTATION/LINK_FORMATS.md` — таблица канона из README §4 + правила совместимости.
5. CI: обе команды в джобе `interop`.

---

#### V-X01 · VMess: ПК экспортирует URL-форму, телефон читает только base64(JSON)
`H` · волна **W2** · оценка **M** · зависит от: каркас корпуса (см. выше)

**Причина.** `vmess::ExportToLink` собирает `vmess://uuid@host:port?...`, а `VmessParser` декодирует payload
как JSON — ссылка с ПК на телефоне не разбирается вообще.

**Правки.**
1. `SOURCE_CODE/pc/src/configs/outbounds/vmess.cpp:104-129` — экспорт в v2rayN v2 (`base64(JSON)`).
2. `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/parse/VmessParser.kt:13-24` — при неудаче
   base64/JSON разобрать URL-форму (обратная совместимость с уже сохранёнными ссылками ПК).
3. `SOURCE_CODE/pc/src/configs/outbounds/vmess.cpp:9-70` — импорт: если payload не URL — попробовать
   base64(JSON) (сейчас ПК понимает только URL-форму, т.е. обратный разрыв тоже есть).

**Код (ПК, экспорт).**
```cpp
QString vmess::ExportToLink() {
    const QUrlQuery tlsQuery(tls->ExportToLink());
    const QUrlQuery netQuery(transport->ExportToLink());
    QJsonObject o{
        {"v", "2"}, {"ps", name}, {"add", server}, {"port", QString::number(server_port)},
        {"id", uuid}, {"aid", QString::number(alter_id)},
        {"scy", security.isEmpty() ? "auto" : security},
        {"net", netQuery.queryItemValue("type").isEmpty() ? "tcp" : netQuery.queryItemValue("type")},
        {"type", netQuery.queryItemValue("headerType")},
        {"host", netQuery.queryItemValue("host")},
        {"path", netQuery.queryItemValue("path")},
        {"tls", tlsQuery.queryItemValue("security") == "tls" ? "tls" : ""},
        {"sni", tlsQuery.queryItemValue("sni")},
        {"alpn", tlsQuery.queryItemValue("alpn")},
        {"fp", tlsQuery.queryItemValue("fp")},
    };
    return "vmess://" + QString::fromUtf8(
        QJsonDocument(o).toJson(QJsonDocument::Compact).toBase64());
}
```

**Код (телефон, приём legacy).**
```kotlin
private fun parseLegacyUrlForm(link: String): ServerSpec? {
    val p = parseUrl(link) ?: return null
    if (p.scheme != "vmess" || p.username.isEmpty() || p.host.isEmpty()) return null
    var net = p.query["type"] ?: "tcp"
    if (net == "h2" || p.query["headerType"] == "http") net = "http"
    return ServerSpec(
        protocol = "vmess", name = p.fragment ?: "", address = p.host,
        port = p.port ?: return null, core = CoreKind.SINGBOX,
        uuid = p.username, alterId = p.query["alterId"]?.toIntOrNull() ?: 0,
        security = p.query["encryption"],
        transport = Transport(type = net, host = p.query["host"], path = p.query["path"]),
        tls = tlsFromQuery(p.query),
    )
}
```

**Совместимость.** Старые ссылки ПК (URL-форма) продолжают импортироваться обеими сторонами; новые —
v2rayN-форма, которую понимают и сторонние клиенты. Сохранённые в БД профили не мигрируют: они хранят поля,
а ссылка строится при экспорте.

**Что теряется и как это закрыто (важно).** В v2rayN-JSON нет места для `packetEncoding`,
`globalPadding`, `authenticatedLength` и `multiplex` (`vmess.cpp:118-121`), которые ПК сейчас пишет в query.
Потерять их молча нельзя, поэтому:
- при экспорте эти значения остаются в query-строке **после** base64-payload
  (`vmess://<base64>?packetEncoding=xudp&globalPadding=true…`) — телефон их игнорирует (он их не поддерживает),
  а ПК при импорте снова их читает;
- если хотя бы одно из полей задано не по умолчанию и включена настройка `vmess_export_legacy` — экспорт
  идёт прежней URL-формой (полный round-trip важнее совместимости со сторонними клиентами).

**Тест.** `LinkInteropCorpusTest` / `LinkInteropTest` на строках `vmess/*`: (а) ссылка из ПК-экспорта →
`VmessParser` даёт тот же `ServerSpec`; (б) legacy URL-форма → тот же результат; (в) `vmess://` с мусором →
`ParseResult.Failed`, не исключение; (г) `vmess/extra-query`: профиль с `packetEncoding=xudp` → экспорт
содержит его в query, повторный импорт на ПК даёт то же значение, телефон разбирает ссылку без ошибки.

**Риск.** Средний: сторонний софт, ожидающий от PHANTOM URL-форму, перестанет понимать экспорт. Митигация:
настройка `vmess_export_legacy` (по умолчанию off) и запись в `LINK_FORMATS.md`.

---

#### V-X02 · WireGuard: `wg://` + `-` против `wireguard://` + `,`
`H` · волна **W2** · оценка **M**

**Причина.** Схема, разделители списков и имена ключей (`local_address` vs `address`) у сторон разные —
WireGuard-профиль с ПК на телефон не переносится.

**Правки.**
1. `SOURCE_CODE/pc/src/configs/outbounds/wireguard.cpp:236-286` — экспорт: схема `wireguard://`,
   `address=a,b`, `reserved=1,2,3`.
2. `SOURCE_CODE/pc/src/configs/outbounds/wireguard.cpp:169-231` — импорт обоих вариантов
   (`wg://`/`wireguard://`, `local_address`/`address`, разделители `-` и `,`).
3. `SOURCE_CODE/pc/src/configs/sub/GroupUpdater.cpp:398-404` — принимать обе схемы.
4. `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/parse/WireGuardParser.kt:9-45` — принимать
   `wg://`, `local_address`, разделитель `-`.

**Код (ПК, экспорт/импорт).**
```cpp
// экспорт
url.setScheme("wireguard");
if (!address.isEmpty()) query.addQueryItem("address", address.join(","));
// Peer::ExportToLink(): reservedStr.join(",")

// импорт
const auto scheme = url.scheme();
if (scheme != "wg" && scheme != "wireguard") return false;
const auto list = [](QString raw) { raw.replace('-', ','); return raw.split(',', Qt::SkipEmptyParts); };
const QString rawLocalAddr = query.queryItemValue("local_address").isEmpty()
                                 ? query.queryItemValue("address")
                                 : query.queryItemValue("local_address");
address = list(rawLocalAddr);
```

**Код (телефон).**
```kotlin
if (parsed.scheme != "wireguard" && parsed.scheme != "wg") return null
val localAddress = (parsed.query["local_address"] ?: parsed.query["address"])
    ?.split(',', '-')?.map { it.trim() }?.filter { it.isNotEmpty() } ?: emptyList()
val reserved = parsed.query["reserved"]?.split(',', '-')?.mapNotNull { it.trim().toIntOrNull() } ?: emptyList()
```

**Совместимость.** Обе стороны читают обе формы — старые ссылки в буфере обмена и в подписках работают.
Миграция не нужна.

**Тест.** Корпус `wireguard/*`: 4 строки (`wg://`+`-`, `wireguard://`+`,`, `local_address`, `reserved=0,5,0`);
round-trip «ПК экспорт → телефон импорт → телефон-`ServerSpec` равен ожидаемому».

**Риск.** Низкий. Проверить, что `FixAddress()` в ПК не отбрасывает адреса после смены разделителя.

---

#### V-X03 · `reserved`: нули выбрасываются
`M` · волна **W2** · оценка **S**

**Причина.** `if (val > 0) reserved.append(val)` превращает `[0,5,0]` в `[5]`; AmneziaWG требует ровно три
байта, и клиент получает нерабочий или иной конфиг.

**Правки.**
1. `SOURCE_CODE/pc/src/configs/outbounds/wireguard.cpp:19-29` — не фильтровать по `> 0`, а отбрасывать только
   нечисловые/пустые; принимать значения 0…255; требовать ровно 3 (иначе сброс с предупреждением).
2. `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/parse/WireGuardParser.kt:27-31` — то же.

**Код.**
```cpp
if (query.hasQueryItem("reserved")) {
    QString raw = query.queryItemValue("reserved");
    raw.replace('-', ',');
    reserved.clear();
    for (const auto& item : raw.split(',', Qt::SkipEmptyParts)) {
        bool ok = false;
        const int v = item.trimmed().toInt(&ok);
        if (ok && v >= 0 && v <= 255) reserved.append(v);
    }
    if (reserved.size() != 3) { reserved.clear(); /* log: reserved needs exactly 3 bytes */ }
}
```

**Совместимость.** Уже сохранённые профили ПК с потерянным `reserved` восстановить нельзя (данных нет);
повторный импорт ссылки исправит.

**Тест.** Корпус `wireguard/reserved-zero`: `reserved=0,5,0` → `[0,5,0]`; `reserved=1,2` → `[]` + предупреждение.

**Риск.** Низкий: изменится поведение только для невалидных конфигов.

---

#### V-X04 · Hysteria2: тип obfs теряется
`M` · волна **W2** · оценка **S**

**Причина.** ПК пишет только `obfs-password`; телефон берёт тип из `obfs=` и при пустом типе не выпускает блок —
obfs молча выключается, соединение не устанавливается.

**Правки.**
1. `SOURCE_CODE/pc/src/configs/outbounds/hysteria.cpp:219-223` — добавить `obfs=salamander` рядом с паролем.
2. `SOURCE_CODE/pc/src/configs/outbounds/hysteria.cpp:59-65` — при импорте читать `obfs` (тип), предупреждать
   при типе ≠ `salamander` (в ПК-модели тип не хранится).
3. `SOURCE_CODE/mobile/.../parse/Hysteria2Parser.kt:24-27` — без изменений; проверить корпусом.

**Код (ПК).**
```cpp
if (!obfs.isEmpty()) {
    query.addQueryItem("obfs", "salamander");
    query.addQueryItem("obfs-password", QUrl::toPercentEncoding(obfs));
}
```

**Совместимость.** Ссылки без `obfs=` продолжают разбираться (телефон не выпускает блок). Старые ссылки ПК
теряли тип — при импорте такой ссылки ПК пишет в лог предупреждение «obfs type missing, assuming salamander».

**Тест.** Корпус `hysteria2/obfs`: телефон → `spec.hysteria.obfsType == "salamander"`,
`spec.hysteria.obfsPassword == "p"`; генератор выпускает `outbounds[0].obfs.type == "salamander"`.

**Риск.** Низкий.

---

#### V-X05 · Hysteria2: диапазон портов в authority
`M` · волна **W2** · оценка **M**

**Причина.** ПК вставляет `host:20000-30000` в authority; `parsePort("20000-30000")` возвращает `null` →
вся ссылка отвергается. Поле `ServerSpec.hysteria.serverPorts` существует, но никто его не заполняет.

**Правки.**
1. `SOURCE_CODE/pc/src/configs/outbounds/hysteria.cpp:236-256` — убрать вставку в authority; писать
   `mport=20000-30000` (через `portsToPorts` → `:` → `-`).
2. `SOURCE_CODE/mobile/.../parse/Hysteria2Parser.kt:17-34` — читать `mport`/`ports`, класть в
   `Hysteria.serverPorts`, валидировать диапазон 1…65535.
3. `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/gen/Outbounds.kt:51-61` — выпускать
   `server_ports` (sing-box `hysteria2`: `option/hysteria2.go:205`).
4. `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/parse/LinkParser.kt:100-102` — оставить
   строгий `parsePort` (диапазон в authority — невалиден) и покрыть тестом.

**Код (телефон).**
```kotlin
val ports = (parsed.query["mport"] ?: parsed.query["ports"])
    ?.replace(':', '-')?.split(',')?.map { it.trim() }?.filter { it.isNotEmpty() }
    ?.filter { r -> r.split('-').all { it.toIntOrNull() in 1..65535 } }
    ?.takeIf { it.isNotEmpty() }?.joinToString(",")
```
```kotlin
// Outbounds.kt, ветка "hysteria2"
h.serverPorts?.split(',')?.takeIf { it.isNotEmpty() }?.let { ports ->
    put("server_ports", buildJsonArray { ports.forEach { add(it.replace('-', ':')) } })
}
```
(Синтаксис sing-box — `server_ports: ["20000:30000"]`, см. `option/hysteria2.go:205` + `protocol/hysteria2/outbound.go:172`.)

**Совместимость.** ПК продолжает **принимать** диапазон в authority (`hysteria.cpp:33-37`) — старые ссылки
читаются. Новые ссылки несут `mport`.

**Проверено по sing-box (снимает перестраховку).** `server_ports` — отдельное поле
(`option/hysteria2.go:205`), а единственная проверка взаимоисключения в `protocol/hysteria2/outbound.go:171-172`
касается `realm`. Значит `server_port` и `server_ports` можно писать одновременно: генератор пишет оба
(`server_port` — первый порт диапазона), и это не ломает валидацию.

**Тест.** Корпус `hysteria2/ports`: (а) `mport=20000-30000` → `serverPorts == "20000-30000"` и генератор
даёт `server_ports: ["20000:30000"]`; (б) legacy-ссылка с `host:20000-30000` → `ParseResult.Failed`
с внятным текстом (не молчаливый отказ); (в) `mport=0-70000` → отброшено.

**Риск.** Средний: если sing-box не примет `server_ports` в конфиге, ядро не стартует. Гейт: юнит-тест
`ConfigGeneratorTest` + `SmokeTest` проверяют JSON против `option`-структур (см. как сделан golden-тест).

---

#### V-X06 · Shadowsocks: `plugin`/`uot` теряются
`M` · волна **W2** · оценка **M**

**Причина.** ПК экспортирует `plugin=obfs-local;obfs=http` и `uot=1`; парсер телефона query не читает, в модели
полей нет → сервер без плагина не подключается.

**Правки.**
1. `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/model/ServerSpec.kt:8-16,50-68` — добавить
   в `Transport`/`ServerSpec` поля `plugin: String?`, `pluginOpts: String?`, `udpOverTcp: Boolean = false`.
2. `SOURCE_CODE/mobile/.../parse/ShadowsocksParser.kt:9-40` — читать `plugin` (формат `name;opts`), `uot`.
3. `SOURCE_CODE/mobile/.../gen/Outbounds.kt:39-45` — выпускать `plugin`, `plugin_opts`, `udp_over_tcp`
   (`option/shadowsocks.go:30-33`).
4. `SOURCE_CODE/pc/src/configs/outbounds/shadowsocks.cpp:135-140` — без изменений (уже экспортирует).

**Код (телефон).**
```kotlin
val pluginRaw = parsed.query["plugin"]?.ifEmpty { null }
val pluginName = pluginRaw?.substringBefore(';')?.ifEmpty { null }
val pluginOpts = pluginRaw?.substringAfter(';', "")?.ifEmpty { null }
// ...
udpOverTcp = parsed.query["uot"] == "1" || parsed.query["uot"] == "true",
```
```kotlin
"shadowsocks" -> buildJsonObject {
    /* ... */
    spec.plugin?.let { put("plugin", it) }
    spec.pluginOpts?.let { put("plugin_opts", it) }
    if (spec.udpOverTcp) put("udp_over_tcp", buildJsonObject { put("enabled", true) })
}
```

**Совместимость.** Новые поля `@Serializable` с дефолтами → миграция Room не нужна (модель хранится как JSON
внутри `ServerEntity`; старые записи читаются с `null`).

**Тест.** Корпус `ss/plugin`: `plugin=obfs-local;obfs=http%3Bobfs-host=x` → `plugin=="obfs-local"`,
`pluginOpts=="obfs=http;obfs-host=x"`, генератор содержит одноимённые ключи.

**Риск.** Низкий; проверить, что `plugin` не ломает sing-box при неизвестном имени (он вернёт ошибку старта —
это ожидаемо и будет видно в логе).

---

#### V-X07 · TUIC/Hysteria2: поля теряются, `allowInsecure` тоже
`M` · волна **W2** · оценка **M**

**Причина.** Парсеры телефона читают 2–3 поля; TLS собирается как `Tls(security="tls", sni=…)` без
`insecure`/`alpn`. В итоге теряются `zero_rtt_handshake`, `heartbeat`, `udp_over_stream`, `upmbps`, `downmbps`,
`hop_interval`, `allowInsecure`.

**Правки.**
1. `SOURCE_CODE/mobile/.../parse/TuicParser.kt:24-30` — читать `zero_rtt_handshake`, `heartbeat`,
   `udp_over_stream`; TLS через `tlsFromQuery(parsed.query)`.
2. `SOURCE_CODE/mobile/.../parse/Hysteria2Parser.kt:24-27` — `upmbps`, `downmbps`, `hop_interval`
   (в `Hysteria` добавить `hopInterval`), TLS через `tlsFromQuery`.
3. `SOURCE_CODE/mobile/.../gen/Outbounds.kt:51-70` — выпускать `zero_rtt_handshake`, `heartbeat`,
   `udp_over_stream`, `hop_interval`.
4. `SOURCE_CODE/mobile/.../parse/LinkParser.kt:215-236` — `tlsFromQuery` уже читает `allowInsecure`/`insecure`/`alpn`;
   использовать его, а не ручной `Tls(...)`.

**Код.**
```kotlin
// TuicParser
tls = tlsFromQuery(parsed.query).let { it?.copy(security = "tls") ?: Tls(security = "tls") },
tuic = Tuic(
    congestion = parsed.query["congestion_control"]?.ifEmpty { null },
    udpRelayMode = parsed.query["udp_relay_mode"]?.ifEmpty { null },
    zeroRtt = parsed.query["zero_rtt_handshake"].isTrue(),
    heartbeat = parsed.query["heartbeat"]?.ifEmpty { null },
    udpOverStream = parsed.query["udp_over_stream"].isTrue(),
)
```
```kotlin
// Outbounds.kt, ветка "tuic"
spec.tuic?.zeroRtt?.let { if (it) put("zero_rtt_handshake", true) }
spec.tuic?.heartbeat?.let { put("heartbeat", it) }
spec.tuic?.udpOverStream?.let { if (it) put("udp_over_stream", true) }
```

**Совместимость.** Только добавление полей с дефолтами; старые записи читаются.

**Тест.** Корпус `tuic/full` и `hysteria2/full`: сравнение полного JSON `ServerSpec` + выборочные ассерты
генератора (`tls.insecure == true`, `alpn == ["h2"]`, `zero_rtt_handshake == true`, `up_mbps == 100`).

**Риск.** Средний: `tlsFromQuery` не знает про «TLS всегда включён» у TUIC/Hysteria2 — карточка требует
`?: Tls(security="tls")`; тест на ссылку без `security=` обязателен.

---

#### V-X08 · ПК: цепочка `replace` в разборе TLS
`L` · волна **W2** · оценка **S**

**Причина.** `TLS::ParseFromLink` (`SOURCE_CODE/pc/src/configs/common/TLS.cpp:195-201`) превращает
`security=false` в `tls` (строка 199), не включает TLS для `security=xtls`, а строка 226 включает TLS при
любом `sni` — три независимых источника неверного `enabled`.

**Правки.**
1. `TLS.cpp:195-201` — явный разбор вместо `replace`-цепочки.
2. `TLS.cpp:226` — убрать `if (!server_name.isEmpty()) enabled = true;`; `sni` без `security` не включает TLS
   (для `xtls`/`reality`/`tls` `enabled` определяется значением `security`).
3. `TLS.cpp:232-260` (`ParseFromJson`) — та же нормализация через общий helper `SecurityToBool`.

**Код.**
```cpp
static bool SecurityEnablesTls(const QString& raw) {
    const auto v = raw.trimmed().toLower();
    return v == "tls" || v == "reality" || v == "xtls" || v == "1" || v == "true" || v == "yes";
}
// ...
if (query.hasQueryItem("security")) enabled = SecurityEnablesTls(query.queryItemValue("security"));
```
```cpp
// строка 226 удаляется целиком:
// if (!server_name.isEmpty()) enabled = true;
```

**Совместимость.** Профили, у которых TLS был включён только из-за `sni`, начнут подключаться без TLS и не
подключатся. Миграция: при загрузке профиля, если `sni` задан и `enabled == false`, писать предупреждение в
лог и НЕ менять поведение автоматически; в отчёте о дефекте это ожидаемое ужесточение.

**Тест.** `pc/tests/TlsParseTest.cpp` (новый, линкует `TLS.cpp`): таблица
`{"security=false"→false, "security=tls"→true, "security=xtls"→true, "sni=a"→false, "security=none&sni=a"→false}`.

**Риск.** Средний (см. совместимость). Гейт: ручная проверка 3 реальных подписок до мёржа.

---

#### V-X09 · `insecure`: ПК понимает `1`, телефон — только `"true"`
`L` · волна **W2** · оценка **S**

**Причина.** ПК нормализует `insecure`/`allowInsecure`/`allow_insecure` через `replace("1","true")`
(`TLS.cpp:205-207`), телефон сравнивает только с `"true"` (`LinkParser.kt:219-234`) → `insecure=1` молча
отключает проверку сертификата на ПК и не отключает на телефоне.

**Правки.**
1. `SOURCE_CODE/mobile/.../parse/LinkParser.kt:219-234` — общий `String?.isTrue()` для всех трёх ключей.
2. Тот же хелпер использовать в `VmessParser`/`TuicParser`/`Hysteria2Parser` (после V-X07).
3. `TLS.cpp:205-207` — оставить, но через `SecurityEnablesTls`-подобный `BoolFromQuery`.

**Код.**
```kotlin
internal fun String?.isTrue(): Boolean =
    this != null && (equals("true", true) || this == "1" || equals("yes", true))
```
```kotlin
val insecure = query["allowInsecure"].isTrue() || query["allow_insecure"].isTrue() || query["insecure"].isTrue()
```

**Совместимость.** Расширяет приём; ничего не ломает.

**Тест.** Корпус `tls/insecure`: `insecure=1`, `allowInsecure=true`, `insecure=0` → `false`.

**Риск.** Низкий.

---

## Итог по части A

| ID | Волна | Оценка | Основная точка правки |
|---|---|---|---|
| V-X01 | W2 | M | `vmess.cpp:104-129`, `VmessParser.kt:13-24` |
| V-X02 | W2 | M | `wireguard.cpp:169-286`, `WireGuardParser.kt:9-45` |
| V-X03 | W2 | S | `wireguard.cpp:19-29` |
| V-X04 | W2 | S | `hysteria.cpp:219-223` |
| V-X05 | W2 | M | `hysteria.cpp:236-256`, `Hysteria2Parser.kt`, `Outbounds.kt:51-61` |
| V-X06 | W2 | M | `ShadowsocksParser.kt`, `Outbounds.kt:39-45` |
| V-X07 | W2 | M | `TuicParser.kt`, `Hysteria2Parser.kt`, `Outbounds.kt:51-70` |
| V-X08 | W2 | S | `TLS.cpp:195-201,226` |
| V-X09 | W2 | S | `LinkParser.kt:219-234` |
