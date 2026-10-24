# Пакет PHANTOM для телефона, версия 1

Формат, в котором PHANTOM на ПК («Экспорт на телефон…») передаёт PHANTOM Mobile подписки,
личности, серверы из правил, профили маршрутизации и сервисные проверки. Источник требований —
спецификация `docs/superpowers/specs/2026-09-23-phantom-mobile-design.md`, раздел 9.
Пример со всеми полями — `docs/mobile/fixtures/bundle-v1.json` (только тестовые значения).

Пишет пакет десктоп (`src/configs/export/MobileBundle.cpp`), читает телефон
(`mobile/sub/.../bundle/BundleCodec.kt`, `BundleImporter.kt`).

## 1. Обёртка

Пакет — один JSON-объект в UTF-8. Он передаётся двумя способами:

- **файл `*.phantom`** — сырой JSON без обёртки (десктоп пишет с отступами);
- **ссылка** `phantom://bundle/<data>`, где `<data>` = base64url(gzip(JSON)):
  - gzip — формат RFC 1952 (заголовок `1f 8b 08`, deflate, CRC-32 и длина в конце),
    не голый zlib (RFC 1950) и не raw deflate;
  - base64url — алфавит `A–Z a–z 0–9 - _` (RFC 4648 §5), десктоп пишет **без** `=` в
    конце; читатель обязан принимать строку и с `=`, и без;
  - ссылка длиннее 64 КБ не копируется в буфер: десктоп предлагает сохранить файл.

Читатель различает варианты по префиксу `phantom://bundle/`; всё остальное разбирается как
JSON. Пробелы и переводы строк по краям отбрасываются.

## 2. Формат (копия спецификации, раздел 9.1)

```json
{
  "version": 1,
  "exportedAt": "2026-09-23T12:00:00Z",
  "identities":    [ {"key": "i1", "name": "...", "userAgent": {"mode": "custom", "value": "..."}, "...": "..."} ],
  "subscriptions": [ {"name": "...", "url": "...", "identity": "i1", "autoUpdateHours": 12} ],
  "servers":       [ {"key": "s1", "name": "...", "link": "vless://..."} ],
  "routeProfiles": [ {"name": "Default", "final": "proxy", "rules": [ {"...": "...", "outbound": "server:s1"} ], "active": true} ],
  "serviceChecks": [ {"name": "Google AI Studio (session)", "...": "..."} ],
  "autoModes":     [ ]
}
```

## 3. Поля

Общие правила:
- имена ключей — camelCase, как в Kotlin-классах пакета (`Bundle.kt`);
- поле, которого нет, принимает значение по умолчанию из таблиц ниже; десктоп всегда пишет
  все шесть массивов верхнего уровня, даже пустые, а в правилах маршрутизации опускает поля
  со значением по умолчанию;
- неизвестные ключи читатель пропускает (`ignoreUnknownKeys`), чтобы пакет от более нового
  десктопа той же версии формата читался;
- пары строк (`extraHeaders`, `urlParams`, `headers`) — массив из двух строк `[имя, значение]`.

### 3.1 Верхний уровень

| Поле | Тип | По умолчанию | Смысл |
|---|---|---|---|
| `version` | int | — (обязательно) | Версия формата. Сейчас `1`. Значение больше поддерживаемого → ошибка «пакет новее приложения», ничего не импортируется. |
| `exportedAt` | string | — (обязательно) | Время экспорта, ISO 8601 UTC с `Z` (`2026-09-23T12:00:00Z`). Только для показа. |
| `identities` | `Identity[]` | `[]` | Личности, на которые ссылаются подписки. |
| `subscriptions` | `Subscription[]` | `[]` | Подписки. |
| `servers` | `Server[]` | `[]` | Серверы, на которые ссылаются правила маршрутизации (`server:<key>`). |
| `routeProfiles` | `RouteProfile[]` | `[]` | Профили маршрутизации. |
| `serviceChecks` | `Check[]` | `[]` | Сервисные проверки. |
| `autoModes` | object[] | `[]` | Авторежимы (формат — спецификация, раздел 6.1). Десктоп v1 пишет пустой массив. |

### 3.2 `Identity` — личность подписки

| Поле | Тип | По умолчанию | Смысл |
|---|---|---|---|
| `key` | string | — | Ключ внутри пакета, на него ссылается `Subscription.identity`. Десктоп: `i<id личности>` или `pc` для глобальных настроек ПК. На телефоне не хранится. |
| `name` | string | — | Имя личности. |
| `userAgent` | `Field` | — | User-Agent. |
| `hwid` | `Field` | — | Заголовок `x-hwid`. |
| `os` | `Field` | — | Заголовок `x-device-os`. |
| `osVersion` | `Field` | — | Заголовок `x-ver-os`. |
| `model` | `Field` | — | Заголовок `x-device-model`. |
| `extraHeaders` | `[имя, значение][]` | `[]` | Прочие заголовки запроса подписки. |
| `urlParams` | `[имя, значение][]` | `[]` | Параметры, которые **дописываются** к URL подписки (не заменяют существующие). |

`Field` = `{"mode": "inherit" | "omit" | "custom", "value": string}`, `value` по умолчанию `""`.
Режимы пишутся **строчными буквами**; в Kotlin `FieldMode` помечается `@SerialName("inherit")`
и т. д. Смысл — как в `include/database/entities/SubIdentity.h`:
- `custom` — отправить `value`;
- `omit` — не отправлять заголовок вовсе;
- `inherit` — значение по умолчанию **телефона** (раздел 5.1 спецификации). Десктоп `inherit`
  не пишет никогда (см. правила экспорта), но читатель обязан его принимать — пакет может
  быть собран вручную.

### 3.3 `Subscription`

| Поле | Тип | По умолчанию | Смысл |
|---|---|---|---|
| `name` | string | — | Имя подписки (имя группы на ПК). |
| `url` | string | — | URL подписки. **Секрет**: содержит токен, в лог не пишется. Ключ совпадения при повторном импорте. |
| `identity` | string \| null | `null` | `key` личности из `identities`. Нет или `null` — подписка без личности (шлёт только UA телефона по умолчанию). Десктоп всегда заполняет. |
| `autoUpdateHours` | int | `12` | Интервал автообновления в часах, `0` — не обновлять. |

### 3.4 `Server` — сервер из правил

| Поле | Тип | По умолчанию | Смысл |
|---|---|---|---|
| `key` | string | — | Ключ внутри пакета; правило ссылается на него как `server:<key>`. Десктоп: `s<id профиля>`. |
| `name` | string | — | Отображаемое имя (может быть очень длинным). |
| `link` | string | — | Share-ссылка сервера (`vless://`, `hy2://`, …) — то, что даёт `ExportToLink()` на ПК. |

На телефоне такой сервер создаётся без подписки («из правил», `fromRules`), и при импорте
`server:<key>` в правилах заменяется на `server:<id созданного сервера>`.

### 3.5 `RouteProfile`

| Поле | Тип | По умолчанию | Смысл |
|---|---|---|---|
| `name` | string | — | Имя профиля. Ключ совпадения при повторном импорте. |
| `final` | `"proxy"` \| `"direct"` | `"proxy"` | Куда идёт трафик, не совпавший ни с одним правилом. |
| `rules` | `Rule[]` | — | Правила по порядку: первое совпавшее решает. |
| `skipped` | string[] | `[]` | Правила ПК, которые не попали в пакет, по строке на правило (см. ниже). Телефон показывает их на экране профиля. |
| `active` | bool | `false` | Профиль был активным на ПК; телефон делает его активным. Не больше одного `true` в пакете. |

`Rule` — `RuleSpec` мобильного `:config` (спецификация, раздел 5.1). Все поля необязательны:

| Поле | Тип | По умолчанию | Поле `route_rules` ПК |
|---|---|---|---|
| `name` | string | `""` | `name` |
| `ipVersion` | int \| null | `null` | `ip_version` (4 или 6) |
| `network` | string[] | `[]` | `network` (на ПК одно значение) |
| `protocol` | string[] | `[]` | `protocol` (на ПК одно значение) |
| `domain`, `domainSuffix`, `domainKeyword`, `domainRegex` | string[] | `[]` | `domain`, `domain_suffix`, `domain_keyword`, `domain_regex` |
| `sourceIpCidr` | string[] | `[]` | `source_ip_cidr` |
| `sourceIpIsPrivate` | bool | `false` | `source_ip_is_private` |
| `ipCidr` | string[] | `[]` | `ip_cidr` |
| `ipIsPrivate` | bool | `false` | `ip_is_private` |
| `sourcePort`, `port` | int[] | `[]` | `source_port`, `port` |
| `sourcePortRange`, `portRange` | string[] | `[]` | `source_port_range`, `port_range` (`"1000:2000"`) |
| `ruleSet` | string[] | `[]` | `rule_set` — **имена** из каталога (`geoip-ru`); значение-URL переносится как есть |
| `packageName` | string[] | `[]` | нет на ПК (только телефон) |
| `wifiSsid`, `wifiBssid` | string[] | `[]` | `wifi_ssid`, `wifi_bssid` |
| `invert` | bool | `false` | `invert` |
| `action` | string | `"route"` | `action`: `route`, `reject`, `hijack-dns`, `sniff`, `resolve` |
| `outbound` | string | `"proxy"` | `outbound_id` (см. правила экспорта): `proxy`, `direct`, `block`, `server:<key>` |
| `rejectMethod` | string \| null | `null` | `reject_method` (для `action = reject`) |
| `sniffers` | string[] | `[]` | `sniffers` (для `action = sniff`) |
| `strategy` | string \| null | `null` | `strategy` (для `action = resolve`) |

`outbound` имеет смысл только при `action = route`.

Строка `skipped` — одно правило ПК, человекочитаемо: `[<имя правила>: ]<причина>`. Причины,
которые пишет десктоп:
- `<атрибут> <значения через ", ">` — правило матчит то, чего на телефоне нет
  (`process_name`, `process_path`, `process_path_regex`, `inbound`); пример из фикстуры:
  `process_path_regex (?i)^J:\\vr2\\.*`;
- `outbound "<имя профиля>": <почему>` — сервер правила нельзя выразить ссылкой (цепочка,
  автоселектор, custom, extra-core) или профиля больше нет;
- `outbound <тег>: not available on the phone` — `warp-bypass` и подобные;
- `action <действие>: not supported on the phone`, `override_address/override_port: not supported on the phone`.
- `final <тег>: not available on the phone, proxy is used instead` — запасной outbound профиля (block, warp-bypass, сервер) заменён на `proxy`; строка без имени правила.

### 3.6 `Check` — сервисная проверка

Схема таблицы `service_checks` ПК (`include/database/entities/ServiceCheck.h`).

| Поле | Тип | По умолчанию | Смысл |
|---|---|---|---|
| `name` | string | — | Имя. Ключ совпадения при повторном импорте. |
| `url` | string | — | Адрес запроса. |
| `method` | string | `"GET"` | HTTP-метод. |
| `headers` | `[имя, значение][]` | `[]` | Заголовки. **Секрет**: `Cookie`, `Authorization`, ключи API. |
| `body` | string | `""` | Тело запроса. |
| `rules` | `CheckRule[]` | `[]` | Правила по порядку, первое совпавшее решает. |
| `defaultVerdict` | string | `"unknown"` | Вердикт, если ни одно правило не совпало. |
| `timeoutMs` | int | `8000` | Таймаут запроса. |
| `authSapisid` | string | `""` | Cookie SAPISID для подписи `SAPISIDHASH` (спецификация, раздел 8). **Секрет.** |
| `authOrigin` | string | `""` | Origin, к которому привязана подпись. |

`CheckRule` = `{"match": "body_contains" | "status_equals" | "header_contains", "value": string,
"header": string (только для header_contains, по умолчанию ""), "verdict": "ok" | "region_blocked" | "unreachable" | "unknown"}`.

## 4. Правила экспорта (десктоп)

Дословно из спецификации, раздел 9.1, с уточнениями реализации:

- **Личность экспортируется разрешённой**: поле INHERIT на ПК становится CUSTOM со значением
  ПК (его UA, HWID, OS, модель из `IdentityDefaults`), OMIT остаётся OMIT. Подписка без
  личности на ПК получает личность из глобальных настроек ПК (`ResolveDefaults`). Цель —
  телефон представляется панели так же, как ПК, и не занимает новый слот устройства.
  На телефоне личность подписки можно сменить.
  - Реализация: берётся то, что ПК **на самом деле отправил бы** (`SubIdentity::Resolve` /
    `ResolveDefaults` с глобальным `sub_send_hwid`): заголовок устройства есть в результате —
    поле `custom` с его значением, нет — `omit`. Пустой UA после разрешения — `omit`.
    Заголовки `x-hwid`, `x-device-os`, `x-ver-os`, `x-device-model` идут в свои поля,
    остальные — в `extraHeaders`; `urlParams` — как есть.
  - Подписка, у которой указанная личность удалена, получает личность глобальных настроек
    (как `GroupUpdater` на ПК).
- **Группы**: только подписки (есть URL), не пул, не `карантин`, не `alive`, не архивные.
  Пул не попадает в пакет, даже если его передали. `autoUpdateHours`: собственный интервал
  группы в минутах → часы с округлением вверх; расписание «ежедневно в HH:MM» → `24`; группа,
  исключённая из автообновления, → `0`; иначе `12`.
- **Профили маршрутизации** — все правила, кроме `process_*`/`inbound` (пропускаются, список
  пропущенных — в отчёте экспорта). `outbound_id` -1 → `proxy`, -2 → `direct`, id профиля →
  сервер кладётся в `servers` (ссылкой share-link) и правило ссылается на его `key`;
  профиль, который нельзя выразить ссылкой (цепочка, custom), — правило пропускается с отчётом.
  - Реализация: правило с `process_*`/`inbound` пропускается **целиком** (без атрибута оно
    поймало бы весь трафик). -3 (block) → `block`; zapret → `direct` (на ПК он и так выходит
    напрямую); `warp-bypass` → правило пропускается. Сырые (raw) профили не экспортируются,
    причина — в отчёте экспорта. `final` профиля: direct и zapret → `direct`, proxy → `proxy`; block, `warp-bypass` и сервер → `proxy` со строкой `final <тег>: not available on the phone, proxy is used instead` в `skipped`.
  - Каждое пропущенное правило попадает и в `skipped` своего профиля, и в общий отчёт
    экспорта (с именем профиля).
- **Проверки** — как есть, со всеми заголовками и `authSapisid`. Известно ложное правило
  `body_contains API_KEY_INVALID → ok` десктоп не чинит: его переписывает на `unknown`
  импорт телефона (`KnownFalseRules`), с предупреждением.
- Экспорт предупреждает одной строкой, что в пакете токены подписок и cookie Google.
- В лог ПК пишется только сводка: `[export] Mobile bundle: N subscriptions, M routes, K checks, S skipped`.
  Содержимое пакета (URL, заголовки, SAPISID) в лог не попадает.

## 5. Импорт (телефон), кратко

Подробно — спецификация 9.1 и задача 13 плана. Совпадение: подписки — по `url`, проверки и
профили — по `name`; совпавшее заменяется (у подписки — имя, личность, интервал; её серверы и
их замеры не трогаются), остальное добавляется. Перед применением показывается экран «что
будет добавлено/заменено». После импорта — обновление подписок и загрузка rule-set.
