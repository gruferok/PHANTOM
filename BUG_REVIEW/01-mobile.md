# Android-клиент (`SOURCE_CODE/mobile`)

Модули `:config`, `:service`, `:sub`, `:data`, `:app`. Ниже — только подтверждённые дефекты.

---

## MOB-1. Правила с `ruleSet` выпадают из конфига, если rule-set не скачался именно в этом запуске

**Серьёзность:** высокая · **Статус:** подтверждён статически (прослежен весь путь
`startLocked` → `ensure` → `Rules.build`) · **Видимость:** пользователь

### Где

| Файл | Строки |
|---|---|
| `service/src/main/kotlin/app/phantom/service/CoreController.kt` | 133–158 (`startLocked`), 140 (`ruleSets(names)`), 146 (warnings только в журнал) |
| `service/src/main/kotlin/app/phantom/service/PhantomRuntime.kt` | 85 (`ruleSets = { names -> ruleSetManager.ensure(names) }`), 96–130 (`watchRuleSetRefresh`) |
| `service/src/main/kotlin/app/phantom/service/ruleset/RuleSetManager.kt` | 31–52 (`ensure`), 55–66 (`refreshAll`), 67–100 (`downloadLocked`) |
| `config/src/main/kotlin/app/phantom/config/gen/Rules.kt` | 30–33 (пропуск правила), 54–66 (`rule_set` в JSON) |
| `config/src/main/kotlin/app/phantom/config/RuleSetCatalog.kt` | 16 (`urlOf` — только имя из каталога) |

### Механизм

`startLocked` собирает имена rule-set из правил и передаёт их в `RuleSetManager.ensure`:

```kotlin
val names = base.route.rules.flatMap { it.ruleSet }.distinct()
val files = if (names.isEmpty()) emptyMap() else ruleSets(names)
input = base.copy(ruleSetFiles = files, generation = 1, bridgeSecret = newSecret())
```

`ensure` **скачивает каждый name заново и возвращает только те, что скачались в этом вызове**.
Это прямо написано в его KDoc:

> Returns only the ones this call actually downloaded — name -> local file path — never the names
> that failed or weren't in the catalogue; **a caller that needs a rule-set's path even when this
> call didn't refresh it reads [dao] itself**.

Единственный вызывающий (`PhantomRuntime:85`) в `dao` не смотрит. Дальше `Rules.build`:

```kotlin
val missingRuleSets = rule.ruleSet.filterNot { ruleSetFiles.containsKey(it) }
if (missingRuleSets.isNotEmpty()) {
    warnings += "rule «$label»: rule-set missing: …"
    continue                       // правило целиком выпадает
}
```

Предупреждения уходят в `events("config: …")` (`CoreController.kt:146`), то есть в журнал
событий, а не на экран; пользователь видит только «VPN запущен».

### Почему это дефект (три отдельных следствия)

1. **Тихая потеря семантики маршрутизации.** Любая сетевая неудача (нет сети, CDN
   `raw.githubusercontent.com` недоступен — типичная ситуация ровно у той аудитории, для которой
   продукт и делается, таймаут 60 с на файл) приводит к тому, что правило выпадает, и трафик
   уходит в `final`. На профиле из `DOCUMENTATION/fixtures/bundle-v1.json` это означает:
   - `{"name":"ru","ruleSet":["geoip-ru"],"outbound":"direct"}` — российские сайты пойдут
     **через прокси** (медленно и с лишним расходом трафика);
   - `{"name":"ru-blocked","ruleSet":["geoip-ru-blocked","geoip-ru-blocked-community"],
     "outbound":"proxy"}` — заблокированные пойдут **напрямую**, то есть просто не откроются.

   Файлы при этом уже лежат в `filesDir/rulesets` и записаны в `RuleSetFileDao` — они просто не
   используются.
2. **Каждый старт VPN заново тянет все rule-set.** `ensure` не смотрит ни на `downloadedAt`, ни
   на наличие файла (в отличие от `refreshAll`, который для этого и написан и вызывается
   `watchRuleSetRefresh` раз в сутки, пока VPN работает). Для профиля с 4–6 rule-set это
   несколько мегабайт на каждое включение, на мобильном трафике, плюс задержка старта.
3. **`rule_set`, заданный URL-ом, не поддерживается вообще.** `DOCUMENTATION/BUNDLE_SPEC_V1.md`
   (§3.5) требует переносить значение-URL «как есть», и ПК так и делает. На телефоне
   `RuleSetCatalog.urlOf(url)` возвращает `null` → `ensure` делает `continue` → имя не попадает в
   `files` → правило выпадает **детерминированно, всегда**. Для такого правила нужен
   `{"type":"remote","format":"binary","url":…}`, а генерируется только `{"type":"local",…}`
   (`Rules.kt:60–65`).

### Как воспроизвести (без сборки — по коду; в сборке — за минуту)

1. Импортировать профиль с правилами `ruleSet` (или взять фикстуру пакета).
2. Один раз запустить VPN при доступной сети — файлы скачаются в `filesDir/rulesets`.
3. Выключить передачу данных (или заблокировать `raw.githubusercontent.com`), запустить VPN
   снова.
4. В журнале: `rule «ru»: rule-set missing: geoip-ru`; в конфиге, отданном ядру, правила нет.

### Что предлагается исправить

- В `CoreController.startLocked` брать готовые пути из `RuleSetFileDao` и **добавлять** к ним то,
  что вернул `ensure` (контракт `ensure` это прямо разрешает), либо перенести слияние внутрь
  `ensure`.
- Не скачивать файл, если он есть и не старше суток (это уже умеет `refreshAll`).
- Для значений-URL поддержать `type: remote`.
- Показывать `config.warnings` в UI (сейчас они только в журнале событий), чтобы «правило
  выпало» не было невидимым.

---

## MOB-2. `transport.type` без проверки: `splithttp` и любое незнакомое значение доходят до sing-box

**Серьёзность:** высокая · **Статус:** подтверждён статически (сверено с кодом sing-box, который
исполняет результат) · **Видимость:** пользователь

Дефект общий с ПК; реализация на ПК разобрана ниже, в разделе «Та же причина на ПК».

### Где

| Файл | Строки |
|---|---|
| `config/src/main/kotlin/app/phantom/config/parse/LinkParser.kt` | 199–212 (`transportFromQuery`) |
| `config/src/main/kotlin/app/phantom/config/gen/Outbounds.kt` | 112–124 (`putTransport`), 115 (`put("type", transport.type)`) |
| `config/src/main/kotlin/app/phantom/config/parse/VlessParser.kt` | 12, 22 (`xrayOnlyTransports = setOf("xhttp")`) |
| `core/third_party/sing-box/option/v2ray_transport.go` | 11 (`enum:"http,ws,quic,grpc,httpupgrade"`), 62–64 (ошибка) |
| `core/third_party/sing-box/constant/v2ray.go` | 4–8 |

### Механизм

`transportFromQuery` нормализует только три случая (`""`/`raw` → `tcp`, `h2` → `http`,
`tcp`+`headerType=http` → `http`) и передаёт **любое другое** значение как есть:

```kotlin
var type = query["type"] ?: ""
if (type.isEmpty() || type == "raw") type = "tcp"
if (type == "h2") type = "http"
if (type == "tcp" && query["headerType"] == "http") type = "http"
return Transport(type = type, …)
```

`putTransport` пишет его в JSON без проверки:

```kotlin
if (transport == null || transport.type.isEmpty() || transport.type == "tcp") return
put("transport", buildJsonObject { put("type", transport.type); … })
```

sing-box принимает ровно пять значений; всё остальное отвергается при разборе конфига:

```go
Type string `json:"type" enum:"http,ws,quic,grpc,httpupgrade"`
…
default:
    return E.New("unknown transport type: " + o.Type)
```

Ядро выбирается по `xrayOnlyTransports = setOf("xhttp")` — значит `type=splithttp` (прежнее,
до сентября 2024, имя XHTTP, которое до сих пор массово встречается в подписках) не считается
XHTTP и уходит в sing-box. Результат: `Start` возвращает ошибку `unknown transport type:
splithttp`, сервер не поднимается. То же для `kcp`, `meek`, `dtls` и любого опечатанного
значения — вместо внятной ошибки импорта получаем отказ старта.

### Та же причина на ПК

| Файл | Строки |
|---|---|
| `SOURCE_CODE/pc/src/configs/common/utils.cpp` | 50–62 (`useXrayVless`: `queryItemValue("type") == "xhttp"`) |
| `SOURCE_CODE/pc/src/configs/sub/GroupUpdater.cpp` | 328–341 (выбор `xrayvless` **только** в ветке `vless://`) |
| `SOURCE_CODE/pc/src/configs/common/transport.cpp` | 15–19 (тип из ссылки как есть), 141–166 (`ExportToJson`) |

Следствия на ПК:

- `vless://…&type=splithttp` → `useXrayVless` не срабатывает → sing-box → та же ошибка;
- `vmess://…&type=xhttp` и `trojan://…&type=xhttp` → Xray-путь вообще не предусмотрен (он есть
  только для `vless://`) → ошибка, хотя Xray такие ссылки поддерживает.

### Как воспроизвести

1. Импортировать ссылку `vless://<uuid>@host:443?type=splithttp&security=tls&sni=…&path=/x#test`.
2. Запустить: ядро возвращает `unknown transport type: splithttp`; на ПК то же в `CheckConfig`.

### Что предлагается исправить

- Нормализовать алиасы при разборе ссылки: `splithttp` → `xhttp`, `raw`/`tcp` → без транспорта
  (уже), при необходимости `h2`→`http` (уже).
- Валидировать итоговый `transport.type` по списку поддерживаемых **для выбранного ядра** и
  отклонять ссылку на этапе импорта с понятным сообщением, а не на старте.
- Расширить выбор ядра (Xray) на `vmess`/`trojan` с `xhttp`, если такие ссылки должны работать.

---

## MOB-3. `POST /v1/bundle` всегда отвечает `200 {"ok":true}` — даже когда пакет отвергнут

**Серьёзность:** средняя · **Статус:** подтверждён статически · **Видимость:** пользователь
(ложный «успех» на отправляющем устройстве)

### Где

| Файл | Строки |
|---|---|
| `sub/src/main/kotlin/app/phantom/sub/sync/LanSyncService.kt` | 328–336 (обработчик POST), 375–386 (`runTransfer`, push) |
| `pc/src/sync/LanSyncService.cpp` | 496–513 (для сравнения: ПК отвечает `400` + текст) |
| `DOCUMENTATION/LAN_SYNC.md` | §3: `500` — «пакет не собрался/**не принят**» |

### Механизм

```kotlin
request.method == "POST" && request.path == "/v1/bundle" -> {
    val line = bundleReceiver(request.body)   // применяет пакет, возвращает строку для журнала
    say(line)
    LanSyncProtocol.buildResponse(200, """{"ok":true}""")
}
```

`bundleReceiver` — `suspend (String) -> String`: «Applies a bundle received from a peer; the
returned line is shown to the user». То есть **признак неудачи возвращается строкой в журнал**, а
HTTP-ответ всё равно `200`. Рядом ПК делает ровно наоборот:

```cpp
const auto failure = receiver_(document.object());
if (!failure.isEmpty()) { answer(LanSync::Status::BadRequest, errorJson(failure)); return; }
answer(LanSync::Status::Ok, QJsonObject{{"ok", true}});
```

### Влияние

- **Телефон → телефон:** `runTransfer(push)` после `request(...)` безусловно пишет «Пакет
  отправлен на X» (`:383`) — даже если принимающая сторона отвергла пакет (несовместимая версия,
  битый JSON, ошибка записи в Room).
- **ПК → телефон:** ПК разбирает ответ и при не-200 показывает причину (`LanSyncService.cpp`,
  ветка `finishClient(... reason ...)`). При мобильном «всегда 200» ПК показывает **успех**, хотя
  импорт не применился — пользователь считает, что настройки синхронизированы, и расхождение
  обнаруживается позже, на другом устройстве.
- Документированный контракт (`LAN_SYNC.md` §3) прямо требует `500` для «пакет не принят».

### Как воспроизвести

1. Отправить с ПК пакет с `version: 2` (или с битым `servers[].link`) на телефон с открытым
   экраном синхронизации.
2. Телефон в журнале пишет причину, но отвечает `200 {"ok":true}`; ПК показывает «Отправлено».

### Что предлагается исправить

- Сделать `bundleReceiver` возвращающим результат (`Result<String>`/`BundleApplyResult`) и
  отвечать `400`/`500` с текстом ошибки, как на ПК.
- В `runTransfer(push)` проверять статус ответа перед «Пакет отправлен».

---

## MOB-4. Room: `version = 2`, но схема `2.json` в репозитории отсутствует

**Серьёзность:** низкая · **Статус:** подтверждён (файловая проверка) · **Видимость:** разработчик

### Где

- `data/src/main/kotlin/app/phantom/data/PhantomDatabase.kt:39–40` — `version = 2`,
  `exportSchema = true`, ниже `MIGRATION_1_2` (аддитивная: `ALTER TABLE` + `CREATE TABLE/INDEX`).
- `data/build.gradle.kts` — `ksp { arg("room.schemaLocation", "$projectDir/schemas") }`.
- `data/schemas/app.phantom.data.PhantomDatabase/` — **только `1.json`** (проверено `find`).

### Почему это дефект

Каталог схем закоммичен и используется как источник для миграционных тестов, но схемы текущей
версии в нём нет: `MIGRATION_1_2` ни разу не проверялась автоматически. `DatabaseTest`
(`data/src/androidTest/.../DatabaseTest.kt`) создаёт базу `inMemoryDatabaseBuilder(...)` без
`MigrationTestHelper`, то есть тестируется только «свежая» схема v2, а обновление существующей
базы v1 → v2 (у пользователей, которые уже ставили приложение) не покрыто. Любая сборка с KSP
заново сгенерирует `2.json` и оставит рабочее дерево грязным.

### Что предлагается исправить

Закоммитить сгенерированный `2.json` и добавить `MigrationTestHelper`-тест 1 → 2 (зависимость
`androidx.room:room-testing` уже подключена в `androidTestImplementation`).

---

## MOB-5. `dnsServerObject`: любая строка, начинающаяся с `local`, становится системным резолвером

**Серьёзность:** низкая · **Статус:** подтверждён статически · **Видимость:** пользователь
(непонятный DNS-резолвинг)

### Где

`config/src/main/kotlin/app/phantom/config/gen/Dns.kt:38`

```kotlin
if (address == "local" || address.startsWith("local")) return buildJsonObject { put("type", "local") }
```

### Механизм и влияние

Задумано ровно одно значение — sing-box-тег `local`. Из-за `startsWith` в «системный резолвер»
превращаются также `localhost`, `localdomain`, `local.example.com` и любая опечатка вида
`loc al`. Для сервера `local.example.com` это означает: вместо DoH/DoT-запроса на этот хост
используется системный резолвер Android — запрос уходит не туда, куда его направил пользователь (и
в обход шифрования, если он выбрал шифрованный DNS). Ошибки при этом нет: конфиг валиден.

### Что предлагается исправить

Сравнивать точно (`address == "local"`), а `http://`/`https://`/`tls://`/`quic://` разбирать по
схеме. Если нужна поддержка «локального суффикса», это отдельное явное правило, а не префикс.
