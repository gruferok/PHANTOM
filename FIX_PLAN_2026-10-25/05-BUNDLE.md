# E. Бандл `BUNDLE_SPEC_V1` (V-B01…V-B05)

Экспорт — ПК: `SOURCE_CODE/pc/src/configs/export/MobileBundle.cpp`; импорт — ПК:
`SOURCE_CODE/pc/src/configs/import/BundleImporter.cpp`, телефон: `SOURCE_CODE/mobile/sub/src/main/kotlin/app/phantom/sub/bundle/BundleImporter.kt`,
кодек: `BundleCodec.kt`. Спецификация — `DOCUMENTATION/BUNDLE_SPEC_V1.md` (создаётся в W6, см. ниже).

Все правки — волна **W6**, кроме V-B01/V-B05, которые входят в W1 (I1: «правило не может молча исчезнуть»)
и в W2 (V-B02 — часть решения D1).

**Документ формата.** `DOCUMENTATION/BUNDLE_SPEC_V1.md` в репозитории отсутствует — он создаётся в W6 (описание
полей, версий, правил совместимости). W1 и W2 правки спеки не ждут: они меняют поведение импорта, а не формат
на проводе, и до появления документа фиксируются в `DOCUMENTATION/LAN_SYNC.md` §«Пакет».

---

#### V-B01 · Неизвестный ключ сервера превращается в `outbound: "proxy"`
`M` · волна **W1** · оценка **S**

**Причина.** `BundleImporter.kt:282-286`: `idByKey[key] ?: return copy(outbound = "proxy")` — правило,
которое должно было идти в конкретный сервер, начинает идти в основной прокси. Предупреждение есть только в
`buildPreview` (`:119-125`), а LAN-путь превью не показывает (`SyncViewModel.kt:113-121`).

**Правки.**
1. `BundleImporter.kt:282-286` — неизвестный ключ → правило **не** переписывается в `proxy`; профиль целиком
   не применяется (fail-closed), а причина попадает в результат импорта.
2. `BundleImporter.kt:220-246` (`applyRouteProfiles`) — собирать `unresolved` и возвращать наружу вместе с
   предупреждениями.
3. `BundleImporter.kt:100-125` (`buildPreview`) — то же условие (сейчас проверка есть, но только как текст).
4. `SyncViewModel` (после V-L05) — предупреждения показываются в диалоге подтверждения, поэтому «тихого»
   пути больше нет.

**Код.**
```kotlin
private fun RuleSpec.resolveServerOutbound(serverIdByKey: Map<String, Long>): RuleSpec? {
    val key = outbound.removePrefix(SERVER_OUTBOUND_PREFIX)
    if (key == outbound) return this                       // не сервер: proxy/direct/block
    val id = serverIdByKey[key] ?: return null              // сервер не разрешён — правило некуда вести
    return copy(outbound = "$SERVER_OUTBOUND_PREFIX$id")
}
```
```kotlin
private suspend fun applyRouteProfiles(b: Bundle, serverIdByKey: Map<String, Long>): Long? {
    ...
    for (route in b.uniqueRouteProfiles()) {
        val resolved = route.rules.map { it.resolveServerOutbound(serverIdByKey) }
        if (resolved.any { it == null }) {
            skippedRoutes += route.name
            continue                                           // профиль не применяем вовсе
        }
        val spec = RouteSpec(rules = resolved.filterNotNull(), final = route.final)
        ...
    }
}
```

**Совместимость.** Профили, импортированные раньше с `proxy`-подменой, останутся как есть (данные уже
записаны); исправление действует на новые импорты. В предупреждении — имена пропущенных профилей.

**Тест.** `sub/src/test/.../bundle/BundleImporterTest.kt`: бандл с правилом `server:s404` → профиль не создан,
`result.warnings` содержит имя профиля и ключ; бандл с валидным ключом применяется без предупреждений.

**Риск.** Низкий: раньше профиль создавался «криво», теперь не создаётся — пользователь видит текст.

---

#### V-B02 · ПК считает «нельзя ссылкой» только 4 типа
`M` · волна **W2** · оценка **S**

**Причина.** `MobileBundle.cpp:182` — `linkless = {chain, autoselector, custom, extracore}`; телефон разбирает
7 схем (`LinkParser.kt:38-47`). Всё остальное (socks/http/hysteria1/naive/ssh/juicity/trusttunnel/shadowtls)
уезжает как `server:<key>`, и на приёмнике такой сервер не создаётся.

**Правки.**
1. `MobileBundle.cpp:181-192` — заменить чёрный список на **белый** из типов, которые телефон умеет
   разбирать.
2. `SOURCE_CODE/testdata/links/protocols.txt` (новый, часть корпуса D1) — список «тип ПК → схема ссылки →
   поддержано телефоном (да/нет)»; тест на обеих сторонах сверяет белый список с этим файлом.

**Код.**
```cpp
// Телефон разбирает ровно эти схемы (LinkParser.parseByScheme); всё прочее
// в бандл уходит как raw-конфиг, которого приёмник не понимает.
static const QSet<QString> linkable = {
    "vless", "vmess", "trojan", "shadowsocks", "hysteria2", "tuic", "wireguard",
};
if (!linkable.contains(server->type) || server->link.isEmpty()) {
    reason = QStringLiteral("outbound \"%1\": %2 cannot be exported as a link")
                 .arg(server->name, server->type.isEmpty() ? QStringLiteral("profile") : server->type);
    return {};
}
```

**Совместимость.** Часть профилей, которые раньше попадали в бандл «как сервер», теперь будут пропущены с
причиной — это корректно (раньше они всё равно не создавались на телефоне).

**Тест.** `pc/tests/BundleExportTypesTest.cpp` (чистая функция `IsLinkableForMobile(type)`): для каждого типа
из `protocols.txt` результат совпадает с колонкой «поддержано телефоном». `LinkParserTest` — те же схемы.

**Риск.** Низкий.

---

#### V-B03 · Неизвестный `identity` затирает существующую привязку
`L` · волна **W6** · оценка **S**

**Причина.** `BundleImporter.kt:166-170`: `identityId = sub.identity?.let { identityIdByKey[it] }` — если ключ
не найден, получается `null`, и при `update` существующей подписки привязка к личности стирается.

**Правки.**
1. `BundleImporter.kt:161-180` — различать «в бандле нет поля» и «поле есть, но ключ неизвестен».
2. `applySubscriptions` — при неизвестном ключе сохранять прежнее `identityId` и добавлять предупреждение.

**Код.**
```kotlin
for (sub in b.uniqueSubscriptions()) {
    val existing = existingByUrl[sub.url]
    val resolved = sub.identity?.let { identityIdByKey[it] }
    if (sub.identity != null && resolved == null) {
        warnings += "Подписка «${sub.name}»: личность «${sub.identity}» не найдена, привязка не изменена"
    }
    val identityId = resolved ?: existing?.identityId
    ...
}
```

**Совместимость.** Только сохранение данных; новые подписки без личности остаются без неё.

**Тест.** `BundleImporterTest`: подписка уже существует с `identityId = 7`, бандл присылает `identity: "none"` →
после импорта `identityId == 7`, есть предупреждение.

**Риск.** Низкий.

---

#### V-B04 · «Выключить автообновление» бандлом невозможно
`L` · волна **W6** · оценка **S**

**Причина.** `BundleImporter.cpp:322,338-341,353` — применяется только `hours > 0`; `autoUpdateHours: 0`
неотличим от «поля нет».

**Правки.**
1. `BundleImporter.cpp:320-345` — различать наличие ключа (`source.contains("autoUpdateHours")`).
2. `SOURCE_CODE/mobile/sub/.../bundle/Bundle.kt:48` (`BundleSubscription.autoUpdateHours: Int = 12`) —
   сделать `Int?` без значения по умолчанию (сейчас дефолт 12 означает «поле всегда есть», и «нет поля» ≠
   «оставить как есть»). Все конструкторы обновляются: `BundleExporter.kt:108`, `BundleImporter.kt:169,173`.
3. `DOCUMENTATION/BUNDLE_*` — зафиксировать: отсутствие поля = «не менять», `0` = «выключить».

**Код.**
```cpp
const bool hasHours = source.contains("autoUpdateHours");
const int hours = source.value("autoUpdateHours").toInt(0);
...
if (hasHours && group->auto_update_minutes != hours * 60) {
    group->auto_update_minutes = hours * 60;      // 0 — выключено
    changed = true;
}
```

**Совместимость.** Старые бандлы без поля работают как раньше (`hasHours == false`).

**Тест.** `pc/tests/BundleAutoUpdateTest.cpp` (чистая функция `ShouldApplyAutoUpdate(hasField, hours, current)`):
`(false, 0, 1440) → не менять`; `(true, 0, 1440) → 0`; `(true, 24, 1440) → не менять`.

**Риск.** Низкий.

---

#### V-B05 · Версия 0 проходит, правило `{}` становится catch-all
`L` · волна **W1** · оценка **M**

**Причина.** `BundleCodec.kt:50` проверяет только `version > SUPPORTED` (`0` проходит);
`RouteSpec.kt:8-16` — все поля с дефолтами (`action="route"`, `outbound="proxy"`), поэтому правило `{}`
превращается в catch-all через `Rules.kt:71-99`.

**Правки.**
1. `BundleCodec.kt:48-60` — принимать только `version in 1..SUPPORTED_VERSION`.
2. `BundleImporter.kt:220-246` — отбрасывать правила без селектора (через `RuleSpec.hasSelector()` из V-M02)
   и, если таких правил больше нуля, отклонять профиль с предупреждением.
3. `BundleCodec.kt` — отдельный тест-кейс на `version: 0` и `version: 99`.
4. ПК-импорт (`BundleImporter.cpp:430-470`) — та же проверка на своей стороне (правило без селектора не
   импортируется), чтобы не полагаться на «телефон прислал валидное».

**Код.**
```kotlin
if (bundle.version !in 1..SUPPORTED_VERSION) {
    return Result.failure(UnsupportedBundleVersionException("версия пакета ${bundle.version} не поддерживается"))
}
```
```kotlin
val empty = route.rules.filterNot { it.hasSelector() }
if (empty.isNotEmpty()) {
    warnings += "Профиль «${route.name}»: правила без условий не импортированы (${empty.size})"
}
val usable = route.rules.filter { it.hasSelector() }
```

**Совместимость.** Бандлы, где правило действительно пустое, теперь не создают «правило-всё»; это
исправление уязвимости, а не регресс. Бандлы версии 1 без пустых правил не затронуты.

**Тест.** `BundleCodecTest`: `{"version":0,…}` → `Result.failure`; `version: 1` с правилом `{}` → импорт без
правила + предупреждение (через `BundleImporterTest`).

**Риск.** Низкий.

---

## Итог по части E

| ID | Волна | Оценка | Основная точка правки |
|---|---|---|---|
| V-B01 | W1 | S | `BundleImporter.kt:220-246, 282-286` |
| V-B02 | W2 | S | `MobileBundle.cpp:181-192` |
| V-B03 | W6 | S | `BundleImporter.kt:161-180` |
| V-B04 | W6 | S | `BundleImporter.cpp:320-345` |
| V-B05 | W1 | M | `BundleCodec.kt:48-60`, `BundleImporter.kt:220-246`, `BundleImporter.cpp:430-470` |
