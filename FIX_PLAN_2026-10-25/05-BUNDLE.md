# E. Бандл `BUNDLE_SPEC_V1` (V-B01…V-B05)

Экспорт — ПК: `SOURCE_CODE/pc/src/configs/export/MobileBundle.cpp`; импорт — ПК:
`SOURCE_CODE/pc/src/configs/import/BundleImporter.cpp`, телефон:
`SOURCE_CODE/mobile/sub/src/main/kotlin/app/phantom/sub/bundle/BundleImporter.kt`, кодек: `BundleCodec.kt`.
Формат на проводе: `DOCUMENTATION/BUNDLE_SPEC_V1.md` — **существует** (218 строк) и описывает ровно это
поведение, включая то, что план меняет. Поэтому спека — не «документ на будущее», а часть правки:

- `:154`, `:203` — прямо предписывают замену недоступного outbound на `proxy` со строкой
  `… proxy is used instead` в `skipped`. Именно это V-B01/V-B02 объявляют дефектом, значит **контракт
  меняется**: реджект вместо подстановки. Спеку правит тот же коммит, что и код, иначе план противоречит
  документации, которую сам же объявляет источником истины.
- `:48` — `ignoreUnknownKeys` для «пакета от более новой версии». Это осознанное решение, и V-B03 его не
  отменяет: неизвестное **поле** по-прежнему игнорируется, отклоняется неизвестная **ссылка** (`identity`),
  потому что она меняет смысл данных, а не только несёт лишнее.
- `:6` ссылается на пример `docs/mobile/fixtures/bundle-v1.json`, которого **в репозитории нет** (каталога
  `docs/` нет вовсе). Этот файл создаётся вместе с корпусом фикстур D1 и попадает в `testdata/` обеих сторон.

Отдельной карточки у спеки нет: правки документа входят в коммиты V-B01, V-B02, V-B03 и в D1.

Все пять дефектов — один класс: **бандл несёт неполные данные, а импортёр восполняет пробелы дефолтами**.
Дефолт `outbound="proxy"` (V-B01), дефолт `action="route"` (V-B05), `identityId = null` (V-B03) — каждый
означает «маршрутизируй туда, куда пользователь не просил». Поэтому общее правило для всей волны:
**отсутствующее или непонятное поле не заменяется дефолтом — пакет отклоняется с причиной** (I1).

## Общий тип результата

```kotlin
// mobile/sub/.../bundle/BundleApplyResult.kt (см. 02-LAN.md, V-L03)
enum class BundleApplyStatus { APPLIED, REJECTED, FAILED }
data class BundleApplyResult(val status: BundleApplyStatus, val reason: String? = null)
```
```cpp
// pc/include/configs/import/BundleApplyResult.h
struct BundleApplyResult {
    enum class Status { Applied, Rejected, Failed };
    Status status = Status::Failed;
    QString reason;
    int importedRules = 0;
    int skippedServers = 0;
};
```
`REJECTED` = «пакет понятен, но применять нельзя» (нет прав/версия/битые правила). `FAILED` = «сломалось по
дороге» (БД, диск).

---

## V-B01 · Неизвестный ключ сервера превращается в `outbound: "proxy"`
`M` · волна **W1** · оценка **S** · зависит от: V-B05 (общая валидация)

**Причина.** `BundleImporter.kt:282-286`: `idByKey[key] ?: return copy(outbound = "proxy")` (вызов `:221`).
То есть правило, адресованное серверу, которого на приёмнике нет, отправляется в «proxy» — т.е. через
активный VPN-сервер, хотя пользователь настраивал отдельный маршрут. Единственное предупреждение — в
`buildPreview` (`:119-125`), а LAN-путь превью не показывает вовсе (`SyncViewModel.kt:113-121`).

**Правки.**
1. `BundleImporter.kt:282-286` — неизвестный ключ → правило не импортируется, `reason` пополняется
   «правило «X»: сервер «key» отсутствует», результат `REJECTED` (весь пакет), а не `APPLIED`.
2. `BundleImporter.kt:221` — пробросить причину наверх в `BundleApplyResult`.
3. Если `final` или `route.final` указывает на неизвестный ключ — `REJECTED` всегда (маршрут по умолчанию
   нельзя угадывать).

**Код.**
```kotlin
private fun resolveOutbound(key: String, idByKey: Map<String, Long>): String? {
    if (key == "direct" || key == "block") return key
    val id = idByKey[key] ?: return null        // null означает «не угадываем»
    return "server:$id"
}

// ...
val outbound = resolveOutbound(rule.outbound, idByKey)
    ?: return Rejected("правило «${rule.name}»: сервер «${rule.outbound}» отсутствует на этом устройстве")
```

**Противорeчие со спекой (осознанное).** `DOCUMENTATION/BUNDLE_SPEC_V1.md:154,203` сегодня требует как раз
обратного — «недоступный outbound заменяется на `proxy`, причина в `skipped`». Правка меняет контракт, поэтому
в том же коммите: (а) строки спеки переписываются на «пакет отклоняется с причиной», (б) в
`BundleImporterTest` появляется кейс на новое поведение, (в) `LAN_SYNC.md` (раздел об ошибках) получает
`422` для `REJECTED`. Без правки документа это не «фикс», а расхождение кода и спеки — то есть V-D08.

**Совместимость.** Пакеты, где все ключи разрешаются, применяются как раньше. Пакеты с чужими ключами теперь
отклоняются целиком — вместо тихой подмены маршрута. Пользователь видит причину в диалоге синхронизации
(V-L03).

**Тест.** `BundleImporterTest` (Kotlin): пакет с правилом на отсутствующий ключ → `REJECTED`, БД не
изменена, `reason` содержит имя правила; пакет, где ключ есть → `APPLIED`. Тот же кейс в C++ для ПК-импорта
(общая фикстура).

**Риск.** Низкий: единственное изменение — вместо неверного правила пакет не применяется.

---

## V-B02 · ПК кладёт в бандл серверы, которые телефон не умеет создавать
`M` · волна **W2** · оценка **S** · зависит от: —

**Причина.** `pc/src/configs/export/MobileBundle.cpp:182` считает «нельзя ссылкой» только
`chain/autoselector/custom/extracore`; телефон разбирает 7 схем (`LinkParser.kt:39-47`; `ss://`, а не `shadowsocks://`), а всё остальное
(`socks`, `http`, `hysteria1`, `naive`, `ssh`, `juicity`, `trusttunnel`, `shadowtls`) уезжает как
`server:<key>`. На приёмнике такие профили не создаются, а правила на них — по V-B01 — уходят в `proxy`.

**Проверено на живом примере (и это хуже, чем в карточке).** Ссылка WireGuard, которую ПК **сам** отдаёт
(`wireguard::ExportToLink`, `pc/src/configs/outbounds/wireguard.cpp:236-248`), собирается как
`wg://host:port?private_key=…&local_address=<v4>-<v6>&public_key=…`: схема — `wg` (`:240`), адреса — один
параметр `local_address` через дефис (`:247`). Телефон же (`mobile/…/parse/WireGuardParser.kt:10-28`) требует
схему `wireguard` (`if (parsed.scheme != "wireguard") return null`), параметр `address` и разделитель `,`.
То есть `wireguard` в списке «телефон умеет» есть, а **формат, в котором его отдаёт ПК, телефон не
разбирает вообще** — сервер не появляется, правило на него уходит в `proxy` (V-B01). Проверка живой ссылкой
такого вида (WARP-совместимый ключ, `local_address=172.16.0.2/32-2606:4700:…/128`, `#name`): ПК её принимает
(`local_address.split("-")`, `wireguard.cpp:180-183`), телефон — отклоняет на первой же строке парсера.

**Правки.**
1. `mobile/…/parse/WireGuardParser.kt:10-28` — принимать **оба** написания: схему `wireguard` и `wg`
   (алиас, которым пользуются WARP-клиенты и сам ПК), параметр `address` и `local_address`, разделитель `,`
   и `-`; `reserved` — и через `,`, и через `-` (ПК экспортирует его через `-`:
   `wireguard.cpp:58-64`). Канон экспорта при этом можно оставить `wg` — совместимость важнее косметики,
   но тогда парсер обязан его принимать.
2. `pc/src/configs/import/MobileBundle.cpp:170-195` — список «экспортируемых типов» = типы, для которых у телефона есть парсер
   (`LinkParser.kt:39-47`): `vless`, `vmess`, `trojan`, `shadowsocks` (на телефоне схема `ss`), `hysteria2`, `tuic`, `wireguard`.
3. Остальные не экспортируются; в результат добавляется `skippedServers` и список имён.
4. Диалог «Экспорт на телефон» показывает «N серверов не перенесено (типы не поддерживаются телефоном)» с
   перечнем; экспорт при этом успешен.

**Код.**
```cpp
static const QSet<QString> kMobileExportable = {
    "vless", "vmess", "trojan", "shadowsocks", "hysteria2", "tuic", "wireguard"
};
// ...
if (!kMobileExportable.contains(profile->type)) { skipped << profile->name; continue; }
```

**Совместимость.** Бандл, собранный новой версией, не содержит непереносимых профилей — на телефоне
импортируется без ошибок. Старые бандлы с такими профилями: телефон отклоняет пакет целиком (V-B01) с
понятной причиной.

**Тест.** `MobileBundleTest` (C++): профили всех 7 поддерживаемых типов → в JSON 7 записей; профиль `socks` →
в JSON нет, `skippedServers == 1`. Round-trip: `MobileBundleTest` → `BundleImporterTest` на телефоне → все
профили созданы.

**Риск.** Средний: часть пользователей не перенесёт SOCKS-серверы (которых и сейчас не переносили — они
ломались молча). Сообщение делает это явным.

---

## V-B03 · Неизвестный `identity` затирает существующую привязку
`L` · волна **W6** · оценка **S** · зависит от: V-B01

**Причина.** `BundleImporter.kt:166-170`: `identityId = sub.identity?.let { identityIdByKey[it] }` —
неизвестный ключ даёт `null`, и привязка подписки к identity **сбрасывается**. После этого запросы подписки
уходят без заголовков/параметров identity, и сервер отвечает 403 — то есть подписка «ломается» после
синхронизации.

**Правки.**
1. `BundleImporter.kt:166-170` — три случая: ключ отсутствует в пакете → **не менять** текущую привязку;
   ключ есть и найден → применить; ключ есть, но не найден → `REJECTED` с причиной (не молчаливое `null`).
2. То же в ПК-импортере (`BundleImporter.cpp`, соответствующий блок) для симметрии.

**Код.**
```kotlin
val identityId = when {
    !sub.hasIdentity -> existing?.identityId          // поля нет — оставить как было
    else -> identityIdByKey[sub.identity]
        ?: return Rejected("подписка «${sub.title}»: identity «${sub.identity}» отсутствует на этом устройстве")
}
```

**Совместимость.** Пакеты без поля `identity` больше не сбрасывают привязку (раньше сбрасывали). Пакеты с
неизвестным ключом отклоняются.

**Тест.** `BundleImporterTest`: подписка с существующей привязкой + пакет без `identity` → привязка не
изменилась; пакет с неизвестным ключом → `REJECTED`; с известным → привязка обновлена.

**Риск.** Низкий.

---

## V-B04 · «Выключить автообновление» бандлом невозможно
`L` · волна **W6** · оценка **S** · зависит от: —

**Причина.** `pc/src/configs/import/BundleImporter.cpp:322,338-341,353` применяет только `hours > 0`, поэтому
`autoUpdateHours = 0` (или отсутствие поля) означает «ничего не менять». Отправитель не может сказать
«выключи автообновление»: значение `0` неотличимо от «поля нет».

**Правки.**
1. Формат: `autoUpdateHours: Int?` — `null`/отсутствует = «не менять», `0` = «выключить», `> 0` = «включить с
   интервалом».
2. `BundleImporter.cpp:322,338-353` — различать эти три случая.
3. `BundleCodec.kt`/`BundleExporter.kt` — сохранять `null` как отсутствие поля, `0` как явный ноль.

**Код.**
```cpp
if (object.contains("autoUpdateHours")) {
    const auto value = object.value("autoUpdateHours").toInt(-1);
    if (value < 0) { /* не менять */ }
    else if (value == 0) { settings.autoUpdate = false; }
    else { settings.autoUpdate = true; settings.autoUpdateHours = value; }
}
```

**Совместимость.** Старые бандлы (поле отсутствует) — поведение как раньше.

**Тест.** `BundleImporterTest` (C++): `0` → `autoUpdate == false`; `null` → настройка не изменилась; `12` →
включено с 12.

**Риск.** Низкий.

---

## V-B05 · Версия 0 проходит, правило `{}` становится catch-all
`L` · волна **W1** · оценка **M** · зависит от: V-M02 (общий `RuleSpec.hasSelector`)

**Причина.** `BundleCodec.kt:50` проверяет только `version > SUPPORTED` — `version: 0` проходит. В
`RouteSpec.kt:8-16` все поля с дефолтами (`action = "route"`, `outbound = "proxy"`), поэтому правило `{}`
превращается в правило без условий → `Rules.kt:71-99` выпускает его в конфиг → sing-box считает его
совпадением со всем (`rule_abstract.go:54-57`). Один пустой объект в пакете отправляет весь трафик в `proxy`.

**Правки.**
1. `BundleCodec.kt:44-56` — `version !in 1..SUPPORTED` → отказ (0, отрицательные, будущие).
2. `RouteSpec`/`RuleSpec` — убрать дефолты `action`/`outbound` (nullable), валидировать при импорте:
   `action` обязателен, `outbound` обязателен для `route`.
3. Импортёр — `rule.hasSelector()` (V-M02) обязателен для каждого правила; иначе `REJECTED` со списком
   правил.
4. `final` пакета должен ссылаться на известный outbound (`direct`, `block` или существующий сервер).

**Код.**
```kotlin
require(bundle.version in 1..SUPPORTED_VERSION) {
    "версия пакета ${bundle.version} не поддерживается (ожидается 1…$SUPPORTED_VERSION)"
}
bundle.routes.forEach { route ->
    route.rules.forEach { rule ->
        require(rule.action.isNotEmpty()) { "правило без action" }
        require(rule.hasSelector()) { "правило «${rule.name}» без условий" }
    }
}
```

**Совместимость.** Бандлы версии 1, собранные текущей версией ПК, проходят (правила в них всегда с
условиями). Правило `{}` в старом бандле теперь отклоняется с причиной вместо тихой подмены маршрута.

**Тест.** `BundleCodecTest`: `version: 0` → отказ; `version: 2` при `SUPPORTED = 1` → отказ; `version: 1` →
ок. `BundleImporterTest`: правило `{}` → `REJECTED`; правило с одним `domain` → `APPLIED`.

**Риск.** Средний: строгая валидация может отклонить пакет, который раньше «применялся» (с опасным
правилом). Это цель карточки.

---

## Сводка

| ID | Волна | Оценка | Зависит от | Основная точка правки |
|---|---|---|---|---|
| V-B01 | W1 | S | V-B05 | `BundleImporter.kt:221,282-286` |
| V-B02 | W2 | S | — | `MobileBundle.cpp:170-195`, `WireGuardParser.kt:10-28`, `wireguard.cpp:236-248` |
| V-B03 | W6 | S | V-B01 | `BundleImporter.kt:166-170` |
| V-B04 | W6 | S | — | `BundleImporter.cpp:322,338-353` |
| V-B05 | W1 | M | V-M02 | `BundleCodec.kt:44-56`, `RouteSpec.kt:8-16`, импортёр |

**Порядок:** V-B05 → V-B01 (общая валидация) в W1; V-B02 — в W2 вместе с корпусом ссылок; V-B03, V-B04 — в W6
вместе со спекой.

**Гейт:** `BundleCodecTest`, `BundleImporterTest` (обе стороны на общей фикстуре), `MobileBundleTest`.
