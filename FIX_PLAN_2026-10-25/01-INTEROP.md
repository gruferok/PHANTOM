# A. Стык ПК ↔ телефон: share-links (V-X01…V-X09)

Общая причина всех девяти дефектов одна: **у формата ссылки нет владельца**. Экспортёр на ПК
(`SOURCE_CODE/pc/src/configs/outbounds/*.cpp`), парсеры на телефоне
(`SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/parse/*.kt`) и импортёр-«диспетчер»
(`LinkParser.kt:28-47`) писали формат независимо, и каждый добавил своё. Фикстур, общих для двух сторон,
в репозитории нет вообще, поэтому расхождение не ловится ни одним тестом.

Поэтому волна W2 начинается не с дефекта, а с **D1 — канонического формата**, и только потом идут карточки.

## D1. Канонические форматы ссылок (делается первым коммитом W2)

| Протокол | Схема | Обязательные поля | Где записано |
|---|---|---|---|
| VMess | `vmess://base64(JSON)` | `v,ps,add,port,id,aid,scy,net,type,host,path,tls,sni,alpn,fp` | v2rayN-совместимый JSON |
| VLESS | `vless://uuid@host:port?…` | `encryption,flow,security,sni,fp,pbk,sid,spx,type,path,host,serviceName,mode` | Xray-совместимый URI |
| Trojan | `trojan://password@host:port?…` | как VLESS, без `encryption/flow` | Xray-совместимый URI |
| Shadowsocks | `ss://base64(method:password)@host:port?plugin&uot` | `plugin` = `name;opts` | SIP002 |
| Hysteria2 | `hysteria2://auth@host:port?…` | `sni,insecure,obfs,obfs-password,mport,upmbps,downmbps,alpn` | hysteria2 URI + `mport` |
| TUIC | `tuic://uuid:password@host:port?…` | `congestion_control,udp_relay_mode,udp_over_stream,zero_rtt_handshake,heartbeat,alpn,insecure` | TUIC v5 URI |
| WireGuard | `wireguard://…` | `private_key,public_key,pre_shared_key,local_address,reserved,mtu` | wg-quick-подобный |

Правила, которые действуют на обе стороны:

1. **Схема-синонимы принимаются, но не экспортируются.** Вход: `hy2://`, `wg://`, `vmess://` в старой
   URL-форме. Выход — только каноническая схема из таблицы.
2. **Списки — через запятую.** `local_address=10.0.0.2/32,fd00::2/128`, `reserved=0,5,0`, `alpn=h2,http/1.1`.
   Приёмник обязан понимать и старый разделитель (`-`) — иначе уже отправленные ссылки перестанут работать.
3. **Булевы флаги — `true|false`,** приёмник принимает дополнительно `1|0`. Это снимает V-X09.
4. **Неизвестные query-параметры не ошибка,** но и не повод менять протокол: игнорируются с логом.
5. **Тело base64** — стандартный алфавит с padding; приёмник терпит URL-safe и отсутствие padding.
6. **Порядок полей в query** не важен; фрагмент `#name` — последний элемент и не кодируется повторно.

**Инфраструктура (первый коммит W2):**

- `SOURCE_CODE/pc/tests/testdata/links/<protocol>/<case>.txt` — по файлу на кейс, содержимое = одна ссылка
  (оканчивается `\n`), имя файла = имя кейса.
- `SOURCE_CODE/pc/tests/LinkInteropTest.cpp` — читает каталог, `Configs::Profile` → `ToLink()` → сравнивает с
  ожидаемым из `<case>.expected` (если есть) и проверяет round-trip `Parse → Export → Parse` (идемпотентность).
- `SOURCE_CODE/mobile/config/src/test/kotlin/app/phantom/config/LinkInteropTest.kt` — тот же каталог, но не
  через относительный путь, а как тестовые ресурсы Gradle:
  `sourceSets["test"].resources.srcDir("../../pc/tests/testdata")`. Один источник фикстур, две реализации.
- `DOCUMENTATION/LINK_FORMATS.md` — таблица выше + примеры; проверяется тестом `DocsLinkFormatsTest`
  (парсит примеры из документа и прогоняет через оба парсера).

Оценка инфраструктуры: **2 дня** (входит в W2 отдельным коммитом, не в карточки).

---

## V-X01 · VMess: ПК экспортирует URL-форму, телефон понимает только base64(JSON)
`H` · волна **W2** · оценка **M** · зависит от: D1

**Причина.** ПК собирает `vmess://uuid@host:port?encryption=…&security=tls…` (`vmess.cpp:104-129`, `url.setScheme`
на `:108`), телефон разбирает только v2rayN-JSON (`VmessParser.kt:13-24`). Ссылка, экспортированная на ПК,
на телефоне не импортируется вообще — а это единственный массовый сценарий переезда.

**Что делать с полями, которых нет в JSON (важно).** В v2rayN-JSON нет места для `packetEncoding`,
`globalPadding`, `authenticatedLength` и `multiplex`, а ПК сейчас пишет их в query (`vmess.cpp:118-121`).
Молча потерять их нельзя, поэтому экспорт **пишет их в query после base64-payload**:

```
vmess://<base64(JSON)>?packetEncoding=xudp&globalPadding=true&authenticatedLength=true&multiplex=1
```

Такую ссылку сторонние клиенты понимают (лишние query-параметры игнорируются), телефон тоже (он их не
поддерживает и не читает), а ПК при импорте снова их подхватывает — round-trip «ПК → ссылка → ПК» остаётся
точным, включая эти четыре поля. Дополнительная страховка: если `multiplex` включён, экспорт по-прежнему
допустим, но в `LINK_FORMATS.md` отмечено, что другие клиенты мультиплексирование из ссылки не восстановят.

**Правки.**
1. `SOURCE_CODE/pc/src/configs/outbounds/vmess.cpp:100-129` — `ExportToLink` собирает JSON и base64.
2. `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/parse/VmessParser.kt:13-24` — после неудачи
   base64-JSON пробовать старую URL-форму (обратная совместимость с уже сохранёнными ссылками).
3. `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/parse/LinkParser.kt:24-31` — `vmess` идёт в
   `VmessParser` (уже так), но `ParseResult.Failed` должен содержать текст, а не «unsupported».
4. `vmess.cpp:120-128` — после base64 дописать в query `packetEncoding`, `globalPadding`,
   `authenticatedLength`, `multiplex`, если они отличаются от дефолтов; `vmess::ParseFromLink` — читать их
   обратно. Для этого в `vmess::ParseFromLink` нужна новая ветка: если в строке после `vmess://` до первого
   `?` нет `@`, считать её base64-JSON (query разбирается как обычно). Ветка «uuid@host:port» остаётся для
   старых ссылок.

**Код (ПК).**
```cpp
QString vmess::ExportToLink() {
    const auto tlsQuery = QUrlQuery(tls->ExportToLink());
    const auto netQuery = QUrlQuery(transport->ExportToLink());

    QJsonObject object{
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
    // v2rayN-диалект: пустые поля остаются пустыми строками, а не отсутствуют.
    return "vmess://" + QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact).toBase64());
}
```
```kotlin
// VmessParser: JSON остаётся основным путём, URL-форма — только чтение.
fun parse(link: String): ServerSpec? {
    val body = link.removePrefix("vmess://").substringBefore('#')
    decodeV2rayN(body)?.let { return it }
    return parseLegacyUrlForm(link)      // uuid@host:port?encryption=&security=&type=
}
```

**Совместимость.** Старые ПК-ссылки (URL-форма) продолжают импортироваться обеими сторонами; новые —
v2rayN-форма, которую понимают и сторонние клиенты. Сохранённые в БД профили не мигрируют: они хранят поля,
а ссылка строится при экспорте.

**Тест.** `LinkInteropTest` / `LinkInteropTest.kt` на каталоге `testdata/links/vmess`:
`canonical`, `with-alpn-fp`, `legacy-url-form`, `garbage-base64` (→ `Failed`, не исключение),
`base64-urlsafe-no-padding`. Плюс round-trip: `ToLink() → Parse → ToLink()` совпадает побайтно.

**Риск.** Низкий: экспорт меняет только текстовое представление; ядро получает конфиг из БД, а не из ссылки.

---

## V-X02 · WireGuard: разные схемы (`wg://` vs `wireguard://`) и разные разделители списков
`H` · волна **W2** · оценка **M** · зависит от: D1

**Причина.** ПК экспортирует `wg://` (`wireguard.cpp:240`), импортирует только `wg://` (`GroupUpdater.cpp:399`)
и разбирает/пишет списки через `-` (`wireguard.cpp:181-184`, `:247`); телефон ждёт `wireguard://`
(`WireGuardParser.kt:10`) и читает `address`/`,` (`:18-26`). Любая ссылка WG не проходит в одну из сторон.

**Правки.**
1. `wireguard.cpp:240` (`url.setScheme("wg")`) — схема `wireguard`.
2. `wireguard.cpp:236-285` (`wireguard::ExportToLink`) — `local_address` через запятую (`:247`);
   **`reserved` пишется не здесь**, а в `Peer::ExportToLink` (`:53-67`), и тоже через `-` — править обе
   функции.
3. `wireguard.cpp:12-31` (`Peer::ParseFromLink`) и `:181-184` (`wireguard::ParseFromLink`) — разбор принимает
   и `,`, и `-`.
4. `SOURCE_CODE/pc/src/configs/sub/GroupUpdater.cpp:399` — `startsWith("wg://") || startsWith("wireguard://")`.
5. `SOURCE_CODE/mobile/.../parse/WireGuardParser.kt:10-30` — принимать обе схемы, `local_address` как синоним
   `address`, разделители `,` и `-`.
6. `SOURCE_CODE/mobile/.../gen/Outbounds.kt` (ветка `wireguard`) — уже отдаёт `reserved` как массив int,
   проверить, что список из `ServerSpec.reserved` не теряет нули (это V-X03 на стороне телефона).

**Код (ПК, экспорт).**
```cpp
url.setScheme("wireguard");
// ...
if (!address.empty()) query.addQueryItem("local_address", QStringList(address).join(","));
if (!reserved.empty()) {
    QStringList parts;
    for (int part : reserved) parts.append(QString::number(part));
    query.addQueryItem("reserved", parts.join(","));
}
```
```kotlin
// WireGuardParser
if (parsed.scheme != "wireguard" && parsed.scheme != "wg") return null
val local = (parsed.query["local_address"] ?: parsed.query["address"])
    ?.split(',', '-')?.map { it.trim() }?.filter { it.isNotEmpty() }.orEmpty()
```

**Совместимость.** Обе схемы и оба разделителя читаются; экспорт — только канонический. Ссылки, сохранённые
в подписках, продолжают работать, `GroupUpdater` их узнаёт.

**Тест.** `testdata/links/wireguard`: `canonical`, `wg-scheme`, `dash-separated`, `ipv6-local`, `no-reserved`.
Round-trip на обеих сторонах; отдельный кейс — импорт через `GroupUpdater` (`GroupUpdaterTest`, PC).

**Риск.** Средний: `GroupUpdater` — общая точка для всех протоколов; правка ограничена одним `if`, но
покрывается тестом на список из 4 схем.

---

## V-X03 · WireGuard: `reserved` теряет нули
`M` · волна **W2** · оценка **S** · зависит от: V-X02

**Причина.** `if (val > 0) reserved.append(val)` (`wireguard.cpp:27`): `[0,5,0] → [5]`. `reserved` — три байта
в заголовке, нули в них значимы; искажение ломает подключение у части провайдеров и делает его
невоспроизводимым. Нули теряет **только ПК**: телефон (`WireGuardParser.kt:23-26`) читает их через
`split(",")` + `mapNotNull { it.toIntOrNull() }` и `0` сохраняет — но зато молча глотает мусор
(`"0,x,5"` → `[0,5]`) и не проверяет ни диапазон, ни количество.

**Правки.**
1. `wireguard.cpp:19-29` — принимать `0`, проверять диапазон `0…255`, требовать ровно 3 значения (иначе
   предупреждение и пустой список).
2. `SOURCE_CODE/mobile/.../parse/WireGuardParser.kt:23-26` — тот же разбор, что в п. 1, но с `,` и `-`:
   `reserved` = ровно 3 значения `0…255`, иначе пустой список. Нули телефон уже сохраняет — здесь
   добавляется только валидация и разделитель `-`.

**Код.**
```cpp
if (query.hasQueryItem("reserved")) {
    const auto raw = query.queryItemValue("reserved");
    const auto parts = raw.split(QRegularExpression("[,|-]"), Qt::SkipEmptyParts);
    QList<int> parsed;
    for (const auto& part : parts) {
        bool ok = false;
        const int value = part.trimmed().toInt(&ok);
        if (!ok || value < 0 || value > 255) { parsed.clear(); break; }
        parsed.append(value);
    }
    reserved = parsed.size() == 3 ? parsed : QList<int>{};
}
```

**Совместимость.** Валидные ссылки читаются как раньше; невалидные (2 значения, 300) теперь дают пустой
`reserved` вместо усечённого — это безопаснее, чем неверный заголовок.

**Тест.** `testdata/links/wireguard`: `reserved-zero` (`0,5,0 → [0,5,0]`), `reserved-two` (`1,2 → []`),
`reserved-out-of-range` (`0,256,1 → []`). Тест на телефоне — тот же набор, потому что правило общее.

**Риск.** Низкий.

---

## V-X04 · Hysteria2: ПК не пишет тип obfs, телефон без типа не выпускает obfs
`M` · волна **W2** · оценка **S** · зависит от: D1

**Причина.** ПК пишет только `obfs-password` (`hysteria.cpp:221-223`); телефон берёт тип из `obfs=`
(`Hysteria2Parser.kt:24-27`), а генератор выпускает блок obfs лишь при непустом типе (`gen/Outbounds.kt:53-59`).
Итог: сервер с obfs подключается без obfs и молча не работает.

**Правки.**
1. `hysteria.cpp:221-223` — писать `obfs=salamander` (единственный поддерживаемый тип в hysteria2) вместе с
   `obfs-password`.
2. `SOURCE_CODE/mobile/.../parse/Hysteria2Parser.kt:24-27` — если `obfs-password` есть, а `obfs` нет, считать
   тип `salamander` (совместимость со старыми ПК-ссылками).
3. `SOURCE_CODE/mobile/.../gen/Outbounds.kt:53-59` — выпускать блок при непустом пароле, а не только типе.

**Код (ПК).**
```cpp
if (!obfs.isEmpty()) {
    query.addQueryItem("obfs", "salamander");
    query.addQueryItem("obfs-password", QUrl::toPercentEncoding(obfs));
}
```
```kotlin
// Hysteria2Parser
val obfsPassword = parsed.query["obfs-password"]?.ifEmpty { null }
val obfsType = parsed.query["obfs"]?.ifEmpty { null } ?: obfsPassword?.let { "salamander" }
```

**Совместимость.** Старые ссылки (`obfs-password` без типа) начинают работать на телефоне; новые несут оба
поля. Серверы без obfs не затрагиваются (`obfsPassword == null`).

**Тест.** `testdata/links/hysteria2`: `obfs-canonical`, `obfs-password-only`, `no-obfs`. На телефоне —
`Hysteria2ParserTest` + `ConfigGeneratorTest` (в JSON появляется `obfs: {type: salamander, password: …}`).

**Риск.** Низкий.

---

## V-X05 · Hysteria2: диапазон портов ПК пишет в authority, телефон отказывается его разбирать
`M` · волна **W2** · оценка **M** · зависит от: D1

**Причина.** ПК вставляет диапазон прямо в authority: `hysteria2://auth@host:20000-30000?…`
(`hysteria.cpp:237-248`), а телефон зовёт `parsePort("20000-30000")` → `null` → ссылка отвергается целиком
(`LinkParser.kt:101-103`, `:172-181`). Поле `ServerSpec.hysteria.serverPorts` (`model/ServerSpec.kt:36`)
не заполняется и не выпускается.

**Правки.**
1. `hysteria.cpp:237-248` — убрать вставку в authority; писать `mport=20000-30000` в query.
2. `Hysteria2Parser.kt` — читать `mport` (и `ports` как синоним), класть в `Hysteria.serverPorts`.
3. `gen/Outbounds.kt` (ветка `hysteria2`) — выпускать `server_ports: ["20000:30000"]` (синтаксис sing-box
   `option/hysteria2.go:205`).

**Код (ПК).**
```cpp
if (!server_ports.empty()) {
    QStringList ranges;
    for (const auto& range : server_ports) ranges.append(QString(range).replace(":", "-"));
    query.addQueryItem("mport", ranges.join(","));
}
url.setPort(server_port);   // authority всегда один порт — так его разбирает любой клиент
```
```kotlin
val serverPorts = (parsed.query["mport"] ?: parsed.query["ports"])
    ?.split(',')?.map { it.trim() }?.filter { it.isNotEmpty() }?.joinToString(",")
// ...
hysteria = Hysteria(..., serverPorts = serverPorts)
```
```kotlin
// Outbounds.kt
spec.hysteria?.serverPorts?.takeIf { it.isNotEmpty() }?.let { ports ->
    put("server_ports", buildJsonArray { ports.split(',').forEach { add(it.replace('-', ':')) } })
}
```

**Проверено по sing-box.** `server_port` и `server_ports` — разные поля, и валидатор не требует
взаимоисключения: единственная проверка «одно из двух» (`protocol/hysteria2/outbound.go:171-172`) относится к
`realm`. Поэтому генерировать оба поля одновременно безопасно и не требует «или-или»: `server_port` остаётся
для совместимости, `server_ports` добавляется рядом.

**Совместимость.** ПК продолжает **принимать** диапазон в authority (`hysteria.cpp:33-37`) — старые ссылки
читаются. Новые несут `mport`, который понимают hysteria-клиенты.

**Тест.** `testdata/links/hysteria2`: `port-range` (round-trip, `server_ports == ["20000:30000"]` в JSON),
`legacy-authority-range` (ПК читает, телефон — нет: ожидаемый `Failed` с текстом «диапазон портов не
поддерживается», а не «invalid port»).

**Риск.** Средний: диапазон портов на телефоне используется ядром при выборе сервера; если sing-box не
примет `server_ports`, ядро не стартует. Митигация: golden-тест `ConfigGeneratorTest` сравнивает JSON с
эталоном, собранным по структуре `option/hysteria2.go`.

---

## V-X06 · Shadowsocks: `plugin` и `uot` не доезжают до телефона
`M` · волна **W2** · оценка **M** · зависит от: D1

**Причина.** ПК экспортирует `plugin`/`uot` (`shadowsocks.cpp:135-140`), а `ShadowsocksParser.kt` query не
читает вовсе; в модели и генераторе полей нет. Сервер с `obfs-local`/`v2ray-plugin` на телефоне не работает.

**Правки.**
1. `SOURCE_CODE/mobile/.../model/ServerSpec.kt` — `val plugin: Plugin? = null` и
   `data class Plugin(val name: String, val opts: String?, val uot: Boolean = false)`.
2. `ShadowsocksParser.kt` — разобрать `plugin` (`name;opts`, opts через `;`), `uot` (`1|true`).
3. `gen/Outbounds.kt` (ветка `shadowsocks`) — `plugin: name`, `plugin_opts: opts`, `uot: true` (поля sing-box
   `option/shadowsocks.go`).
4. Room-схема: `ServerSpec` сериализуется целиком (`@Serializable`), миграция не нужна — проверить, что
   `plugin` не попал в первичный ключ/индексы.

**Код.**
```kotlin
val plugin = parsed.query["plugin"]?.let { raw ->
    val decoded = URLDecoder.decode(raw, "UTF-8")
    val name = decoded.substringBefore(';')
    val opts = decoded.substringAfter(';', "").ifEmpty { null }
    if (name.isEmpty()) null else Plugin(name, opts, uot = parsed.query["uot"] in setOf("1", "true"))
}
```

**Совместимость.** Серверы без плагина не меняются; ссылки с плагином начинают работать. Обратный экспорт
(телефон → ПК) в проекте отсутствует, поэтому asymmetry не возникает.

**Тест.** `testdata/links/shadowsocks`: `plugin-obfs`, `plugin-v2ray-opts`, `uot-only`, `ss2022`.
`ConfigGeneratorTest` — в JSON `plugin: "obfs-local"`, `plugin_opts: "obfs=tls;obfs-host=…"`, `uot: true`.

**Риск.** Средний: `plugin_opts` — строка со `;`, нельзя повторно кодировать; тест фиксирует точное значение.

---

## V-X07 · TUIC/Hysteria2: теряются поля, включая TLS-флаги
`M` · волна **W2** · оценка **M** · зависит от: D1

**Причина.** ПК выгружает `zero_rtt_handshake`, `heartbeat`, `udp_over_stream` и TLS (`tuic.cpp:76-87`),
`upmbps`/`downmbps`/`hop_interval` (`hysteria.cpp:226-230`); парсеры телефона читают по 2–3 поля, а TLS
собирают как `Tls(security = "tls", sni = …)` без `insecure`/`alpn`/`fp` (`TuicParser.kt:24-30`,
`Hysteria2Parser.kt:24-27`). Потеря `allowInsecure` — функциональная: сервер с самоподписанным
сертификатом не подключается.

**Правки.**
1. `SOURCE_CODE/mobile/.../model/ServerSpec.kt:40-43` — `Tuic` сейчас содержит только
   `congestion`/`udpRelayMode`: добавить `zeroRtt: Boolean = false`, `heartbeat: String? = null`,
   `udpOverStream: Boolean = false`. В `Hysteria` (`:31-37`) есть `upMbps`/`downMbps`/`serverPorts`, но
   `hopInterval` **нет** — добавить `hopInterval: String? = null` (ПК пишет `hop_interval`,
   `hysteria.cpp:229`).
2. `TuicParser.kt:24-30`, `Hysteria2Parser.kt:24-27` — дочитать query-поля.
3. Общий хелпер разбора TLS в `LinkParser.kt` — один на все парсеры: `security`, `sni`, `peer`, `alpn`, `fp`,
   `allowInsecure|insecure|allow_insecure` (значения `1|true`).
4. `gen/Outbounds.kt` — `zero_rtt_handshake`, `heartbeat`, `udp_over_stream` в JSON TUIC; `up_mbps`,
   `down_mbps` в hysteria2 (это поля `option/hysteria2.go`, а не информационные).

**Код.**
```kotlin
internal fun parseTls(q: Map<String, String>): Tls? {
    val security = q["security"]?.lowercase()?.takeIf { it in setOf("tls", "reality", "xtls") } ?: return null
    return Tls(
        security = security,
        sni = (q["sni"] ?: q["peer"])?.ifEmpty { null },
        alpn = q["alpn"]?.split(',')?.filter { it.isNotBlank() }.orEmpty(),
        fingerprint = q["fp"]?.ifEmpty { null },
        insecure = q["allowInsecure"]?.isTruthy() ?: q["insecure"]?.isTruthy() ?: q["allow_insecure"]?.isTruthy() ?: false,
        realityPublicKey = q["pbk"]?.ifEmpty { null },
        realityShortId = q["sid"]?.ifEmpty { null },
        spiderX = q["spx"]?.ifEmpty { null },
    )
}

private fun String.isTruthy() = this == "1" || equals("true", ignoreCase = true)
```

**Совместимость.** Ссылки без этих полей не меняются; существующие профили в БД не мигрируют, потому что
недостающие поля приходят только с новой ссылкой (переимпорт).

**Тест.** `testdata/links/tuic`: `full-fields`, `udp-over-stream`, `zero-rtt`; `hysteria2`: `bandwidth`,
`hop-interval`, `insecure-1`. На телефоне `TuicParserTest`/`Hysteria2ParserTest` сравнивают весь `ServerSpec`
целиком, а не отдельные поля — иначе следующее забытое поле опять пройдёт незамеченным.

**Риск.** Низкий, но требует правки модели: `ServerSpec` сериализуется в Room (kotlinx.serialization), новые
поля nullable/с дефолтами — старые записи читаются без миграции.

---

## V-X08 · ПК: `security=false` включает TLS, а `security=xtls` — нет
`L` · волна **W2** · оценка **S** · зависит от: D1

**Причина.** `TLS::ParseFromLink` (`TLS.cpp:191-207`) — цепочка `replace`: `"false" → "tls"` (то есть
`security=false` включает TLS), `"xtls"` не заменяется и не попадает в список «включено», при этом любой
`sni` форсит `enabled = true` (`:226`). Ошибки тихие: сервер с `security=none` получает TLS и молча не
подключается.

**Правки.**
1. `TLS.cpp:191-207` — заменить цепочку на явный разбор:

```cpp
static std::optional<bool> ParseTlsSecurity(const QString& raw) {
    const auto value = raw.trimmed().toLower();
    if (value.isEmpty() || value == "none" || value == "false" || value == "0") return false;
    if (value == "tls" || value == "reality" || value == "xtls" || value == "1" || value == "true") return true;
    return std::nullopt;             // неизвестное значение — не угадываем
}
```
2. `TLS.cpp:226` — не включать TLS из-за одного `sni`; `sni` без `security` — предупреждение в лог и
   `enabled = false` (fail-closed для ссылки: сервер не «внезапно» станет TLS).

**Совместимость.** Ссылки с `security=tls|reality` читаются как раньше; `security=false|none|0` больше не
включают TLS (это исправление); `security=xtls` теперь включает TLS. Неизвестное значение — предупреждение
`qWarning` и `false`.

**Тест.** `pc/tests/TlsParseTest.cpp`: таблица `("tls",true) ("reality",true) ("xtls",true) ("none",false)
("false",false) ("0",false) ("1",true) ("",false)`; отдельный кейс `sni` без `security` → `enabled == false`.

**Риск.** Средний: смена поведения для «случайно работавших» ссылок (`security=false` + `sni` раньше
подключались по TLS). Тест фиксирует новое поведение, в `LINK_FORMATS.md` — строка о правиле.

---

## V-X09 · `insecure=1` понимает только ПК
`L` · волна **W2** · оценка **S** · зависит от: V-X07

**Причина.** ПК: `insecure=1 → true` (`TLS.cpp:206-208`); телефон проверяет только строку `"true"`
(`LinkParser.kt:219-234`). ПК экспортирует `allowInsecure=1` — и телефон теряет флаг, а с ним и подключение к
серверу с самоподписанным сертификатом.

**Правки.**
1. `LinkParser.kt:219-234` — `isTruthy()` из V-X07 (`1|true`), три имени поля (`allowInsecure`, `insecure`,
   `allow_insecure`).
2. `TLS.cpp` — экспорт `allowInsecure=1` оставить как есть (это самое распространённое написание), но
   приёмник на телефоне обязан понимать оба.

**Код.** См. `parseTls` в V-X07 — отдельной правки не требуется, карточка закрывается тем же хелпером;
тест ниже проверяет именно её.

**Совместимость.** Обе стороны понимают `1` и `true`; экспорт не меняется.

**Тест.** `testdata/links/{vless,trojan,tuic,hysteria2}`: `insecure-1`, `insecure-true`, `allow-insecure-alias`.
На телефоне `TlsParseTest.kt` — таблица значений.

**Риск.** Нет.

---

## Сводка волны W2

| ID | Тяжесть | Оценка | Зависит от | Основная точка правки |
|---|---|---|---|---|
| D1 | — | M (2 дня) | — | `testdata/links`, `LinkInteropTest`, `LINK_FORMATS.md` |
| V-X01 | H | M | D1 | `vmess.cpp:100-129`, `VmessParser.kt:13-24` |
| V-X02 | H | M | D1 | `wireguard.cpp:12-31, 53-67, 181-184, 236-285`, `GroupUpdater.cpp:399`, `WireGuardParser.kt:9-30` |
| V-X03 | M | S | V-X02 | `wireguard.cpp:21-30`, `WireGuardParser.kt:23-26` |
| V-X04 | M | S | D1 | `hysteria.cpp:221-223`, `Hysteria2Parser.kt:24-27` |
| V-X05 | M | M | D1 | `hysteria.cpp:237-248`, `Hysteria2Parser.kt`, `gen/Outbounds.kt` |
| V-X06 | M | M | D1 | `ServerSpec.kt`, `ShadowsocksParser.kt`, `gen/Outbounds.kt` |
| V-X07 | M | M | D1 | `tuic.cpp:76-87`, `hysteria.cpp:226-229`, `ServerSpec.kt:31-43`, `TuicParser.kt`, `Hysteria2Parser.kt`, `LinkParser.kt:216-234` |
| V-X08 | L | S | D1 | `TLS.cpp:191-207,226` |
| V-X09 | L | S | V-X07 | `LinkParser.kt:219-234` |

**Порядок внутри волны:** D1 → V-X01 → V-X02 → V-X03 → V-X08 → X09 → V-X04 → V-X05 → V-X06 → V-X07.
Причина: сначала формат и фикстуры (иначе каждый фикс меняет контракт), затем H-дефекты, затем TLS-мелочи,
затем «поля» (V-X06/V-X07) — они самые объёмные и затрагивают модель.

**Гейт волны:** `LinkInteropTest` (C++) и `LinkInteropTest.kt` зелёные на одном каталоге фикстур;
`DOCUMENTATION/LINK_FORMATS.md` содержит таблицу D1 и проверяется `DocsLinkFormatsTest`.
