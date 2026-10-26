# D. Телефон: маршрутизация, rule-set, разбор, подписки (V-M01…V-M12)

Модули: `SOURCE_CODE/mobile/config` (парсеры, модель, генератор конфига), `service` (ядро, VPN-сервис,
rule-set), `app` (UI), `sub` (подписки, бандл). V-M12 — не дефект, а документированное ограничение; карточка
фиксирует, как его показать пользователю.

Два H-дефекта (V-M01, V-M02, V-M03, V-M04) объединены общей идеей: **мобильная сторона угадывает там, где
должна отказывать**. Все четыре карточки вводят один и тот же принцип (I1, fail-closed): либо конфиг
однозначен, либо старт не происходит с текстом для пользователя.

---

## V-M01 · «ONLY только PHANTOM» превращается в «весь трафик, кроме PHANTOM»
`H` · волна **W1** · оценка **M** · зависит от: —

**Причина.** `AppPickerScreen.kt:66-70,134-144` показывает все установленные приложения, включая сам PHANTOM;
`ConfigGenerator.kt:161-169` при `ONLY` пишет выбранные пакеты в `include_package` как есть;
`AndroidPlatform.kt:79-97` **первым делом** выкидывает собственный пакет из include, и если список опустел —
уходит в ветку `addDisallowedApplication(exclude + self)`. Пользователь просил «только PHANTOM», получил
«всё, кроме PHANTOM» — инверсия области захвата, то есть весь трафик ушёл в туннель, которого он не просил.

**Правки.**
1. `config/src/main/kotlin/app/phantom/config/gen/ConfigGenerator.kt:161-169` — фильтровать
   `input.ownPackage` из `include_package`; если после фильтра список пуст, а режим `ONLY` — бросить
   `UnsupportedRouteException` (новый тип рядом с `UnsupportedServerException`) с текстом «Нельзя направить в VPN только PHANTOM: приложение всегда вне
   туннеля».
2. `service/src/main/kotlin/app/phantom/service/AndroidPlatform.kt:79-97` — не добавлять `service.packageName`
   в exclude, когда задан непустой include; вместо тихого фолбэка — `IllegalStateException` (в debug) и
   запись в лог (в release): конфиг с пустым include не должен доходить до платформы.
3. `app/src/main/kotlin/app/phantom/mobile/ui/route/AppPickerScreen.kt:66-70,134-144` — в `loadInstalledApps`
   исключить `context.packageName`; если пользователь уже сохранил такой профиль, показать предупреждение в
   `RouteEditScreen`.

**Код.**
```kotlin
// ConfigGenerator
private fun tunInbound(input: GenerateInput): JsonObject = buildJsonObject {
    // ...
    val onlyThese = input.route.appsMode == AppsMode.ONLY
    if (onlyThese) {
        val selected = input.route.apps.filter { it != input.ownPackage }
        if (selected.isEmpty()) throw UnsupportedRouteException(
            "Нельзя направить в VPN только PHANTOM: приложение всегда вне туннеля. Выберите другие приложения или режим «все»"
        )
        put("include_package", buildJsonArray { selected.forEach { add(it) } })
    } else {
        val exclude = mutableListOf(input.ownPackage)
        if (input.route.appsMode == AppsMode.EXCEPT) exclude += input.route.apps
        put("exclude_package", buildJsonArray { exclude.forEach { add(it) } })
    }
}
```
```kotlin
// AndroidPlatform — «include, который стал пустым» больше не превращается в deny-all
val include = options.includePackage.toList()
if (include.isNotEmpty()) {
    check(include.none { it == service.packageName }) { "include_package must not contain our own package" }
    include.forEach { /* addAllowedApplication как сейчас */ }
} else {
    /* deny-list как сейчас */
}
```

**Совместимость.** Сохранённые профили с `ONLY` и собственным пакетом в списке: при следующем старте
пользователь увидит ошибку и должен поправить профиль (это лучше, чем молча пустить весь трафик). Профили без
своего пакета не затрагиваются. `ownPackage` уже передаётся в `GenerateInput` — новых полей не нужно.

**Тест.** `config/src/test/.../ConfigGeneratorTest.kt`: (а) `ONLY = [ownPackage]` → `UnsupportedRouteException`;
(б) `ONLY = [ownPackage, "org.telegram.messenger"]` → `include_package == ["org.telegram.messenger"]`;
(в) `ONLY = []` → `exclude_package == [ownPackage]`; (г) `ALL`/`EXCEPT` не изменились.
Плюс `service`-тест `VpnServiceConfigTest`: конфиг с пустым include не доходит до `AndroidPlatform`
(платформа получает только непустой include либо null).

**Риск.** Средний: бросок исключения меняет путь «профиль был сохранён и раньше работал». Покрыт тестом (а) в
`ConfigGeneratorTest` и сообщением, которое видит пользователь (`VpnState.Failed(error)`).

---

## V-M02 · Правило без условий и порт `0` становятся catch-all
`H` · волна **W1** · оценка **M** · зависит от: —

**Причина.** `RouteViewModel.kt:156-166` для `PORT` пишет `port = listOfNotNull(value.toIntOrNull())`:
`"abc"` или `""` дают пустой список. `QuickRuleForm.kt:91-96` включает кнопку по `isNotBlank()` — числовая
клавиатура длину не ограничивает, `99999` проходит. `Rules.kt:29-48` правило не проверяет, а
`buildRuleObject` (`:71-99`) при пустом `port` выпускает объект только с `action`+`outbound`. Ядро
(`core/third_party/sing-box/route/rule/rule_abstract.go:54-57`) считает правило без условий совпадающим со
**всем** — то есть одно недописанное правило отправляет весь трафик в выбранный outbound.

**Правки.**
1. `config/src/main/kotlin/app/phantom/config/model/Rules.kt` — `RuleSpec.hasSelector(): Boolean` (любое из
   `ipVersion, network, protocol, domain…, port, portRange, ruleSet, packageName, wifiSsid, wifiBssid,
   sourceIpIsPrivate, ipIsPrivate` непусто). `invert` и `action` селекторами не считаются.
2. `Rules.kt:29-48` — `if (!rule.hasSelector()) → failures += "правило «label» без условий"; continue`
   (см. п. 5 — итог: старт не происходит).
3. `RouteViewModel.kt:156-166` — `PORT`: `value.toIntOrNull()?.takeIf { it in 1..65535 }`; если `null` —
   `_error.value = "Порт должен быть числом 1…65535"`, правило не добавляется.
4. `app/.../route/QuickRuleForm.kt:91-96` — валидация по типу правила: PORT — диапазон, DOMAIN/IP_CIDR — не
   пусто и не содержит пробелов, RULE_SET — имя из каталога.
5. `ConfigGenerator.kt` (`generate()`) — после `Rules.build` при непустом `failures` бросать
   `UnsupportedRouteException(failures.joinToString("\n"))`.

**Код.**
```kotlin
// Rules.kt
fun RuleSpec.hasSelector(): Boolean =
    ipVersion != null || network.isNotEmpty() || protocol.isNotEmpty() ||
    domain.isNotEmpty() || domainSuffix.isNotEmpty() || domainKeyword.isNotEmpty() ||
    domainRegex.isNotEmpty() || sourceIpCidr.isNotEmpty() || sourceIpIsPrivate ||
    ipCidr.isNotEmpty() || ipIsPrivate || sourcePort.isNotEmpty() || sourcePortRange.isNotEmpty() ||
    port.isNotEmpty() || portRange.isNotEmpty() || ruleSet.isNotEmpty() ||
    packageName.isNotEmpty() || wifiSsid.isNotEmpty() || wifiBssid.isNotEmpty()
```
```kotlin
// RouteViewModel.buildRule — PORT
QuickRuleKind.PORT -> {
    val port = value.toIntOrNull()
    require(port != null && port in 1..65535) { "Порт должен быть числом 1…65535" }
    RuleSpec(name = value, port = listOf(port), outbound = outbound)
}
```

**Совместимость.** Профили с уже сохранёнными невалидными правилами не запустятся и покажут, какое правило
исправить. Профили с корректными правилами не меняются. Ограничение «порт 1…65535» совпадает с тем, что
делает sing-box.

**Тест.** `RulesTest.kt`: правило без селекторов → ошибка и `generate()` бросает; `port = [443]` → JSON с
`port: [443]`; `RouteViewModelTest`: PORT `"99999"`/`"abc"`/`""` → правило не добавлено, `_error` заполнен.
Плюс табличный тест «каждое поле-селектор по одному даёт валидное правило» — чтобы новое поле не забыли
добавить в `hasSelector()`.

**Риск.** Средний: fail-closed может заблокировать старт у пользователя с «полупустым» правилом — это
намеренно (правило, которое сейчас отправило бы весь трафик, опаснее, чем отказ). Сообщение указывает имя
правила.

---

## V-M03 · Пропавший rule-set: правило молча выпадает, трафик уходит в `final`
`H` · волна **W1** · оценка **L** · зависит от: V-M02 (общий путь валидации)

**Причина.** `CoreController.kt:135-150` берёт только то, что вернул `ruleSets(names)`;
`RuleSetManager.kt:31-52` (`ensure`) скачивает **каждый** запрошенный rule-set заново и возвращает только
скачанное в этом вызове (KDoc это прямо разрешает), а единственный вызывающий (`PhantomRuntime.kt:85`) в DAO
не смотрит. `Rules.kt:29-48` при отсутствующем файле пишет warning и **пропускает** правило, warnings уходят
только в `events(...)` (`CoreController.kt:148`). Итог: правило исчезает, трафик идёт в `final` — то есть
ровно то, чего пользователь не хотел, и без единого видимого сообщения.

**Правки.**
1. `service/src/main/kotlin/app/phantom/service/ruleset/RuleSetManager.kt:31-52` — `resolve(names)`:
   сначала для каждого имени прочитать `dao.getByName`; скачивать только отсутствующие/битые; вернуть
   пару `(files: Map<String,String>, missing: List<String>)`.
2. `service/src/main/kotlin/app/phantom/service/CoreController.kt:135-150` — использовать `resolve`;
   при непустом `missing` → `fail("Не скачаны rule-set: ${missing.joinToString()}")`, ядро не запускать.
3. `config/.../gen/Rules.kt:29-48` — отсутствующий rule-set не «пропускать с warning», а добавлять в
   `failures` (причина та же, что в V-M02 п. 5).
4. `PhantomRuntime.kt:85` — передавать DAO в `RuleSetManager` (обычно уже передаётся; проверить).

**Код.**
```kotlin
suspend fun resolve(names: Collection<String>): RuleSetResolution = withContext(Dispatchers.IO) {
    val files = mutableMapOf<String, String>()
    val missing = mutableListOf<String>()
    for (name in names) {
        val cached = dao.getByName(name)?.takeIf { it.lastError == null && it.localPath != null }
        val path = cached?.localPath?.takeIf { File(it).exists() }
            ?: download(name, RuleSetCatalog.urlOf(name) ?: return@withContext RuleSetResolution(files, names.toList()))?.also { files[name] = it }
        if (path != null) files[name] = path else missing += name
    }
    RuleSetResolution(files, missing)
}

data class RuleSetResolution(val files: Map<String, String>, val missing: List<String>)
```
```kotlin
// CoreController.startLocked
val resolution = if (names.isEmpty()) RuleSetResolution(emptyMap(), emptyList()) else ruleSets.resolve(names)
if (resolution.missing.isNotEmpty()) {
    return fail("Не скачаны rule-set: ${resolution.missing.joinToString(", ")}. Проверьте сеть или удалите правило")
}
```

**Совместимость.** Раньше при недоступной сети ядро запускалось без правила (трафик шёл в `final`); теперь
старт прерывается с текстом. Офлайн-режим: если файлы уже в кеше, старт проходит без сети — это и есть
основной сценарий.

**Тест.** `CoreControllerRuleSetTest` (JVM, фейковый DAO): (а) файл в кеше → старт успешен, `ensure` не
вызывался; (б) файла нет, скачивание падает → `VpnState.Failed` с именем rule-set, `core.start` не вызван;
(в) файла нет, скачивание успешно → старт успешен. `RulesTest`: правило с отсутствующим rule-set → ошибка.

**Риск.** Средний: пользователь с давно битым rule-set больше не сможет запустить VPN «как раньше» — сообщение
объясняет, какое правило удалить. Это осознанный выбор I1.

---

## V-M04 · Транспорт `splithttp` валит старт ядра
`H/M` · волна **W2** · оценка **M** · зависит от: —

**Причина.** `LinkParser.kt:199-212` (`transportFromQuery`) нормализует только `""`, `raw`, `h2` и
`headerType=http`; `Outbounds.kt:112-124` (`putTransport`) пишет `transport.type` как есть, а sing-box
принимает только `http,ws,quic,grpc,httpupgrade` (`option/v2ray_transport.go:11`, `:62-64`). Xray-мост
выбирается только для `type == "xhttp"` (`VlessParser.kt:12,22`), поэтому `splithttp` (прежнее имя XHTTP)
попадает в sing-box и ядро не стартует. На ПК та же логика в `utils.cpp:50-63` (`type == "xhttp"`).

**Правки.**
1. `LinkParser.kt:199-212` — таблица нормализации: `raw|"" → tcp`, `h2 → http`, `splithttp → xhttp`;
   неизвестный тип → `ParseResult.Failed("неизвестный транспорт: …")`, а не «как есть».
2. `config/.../parse/VlessParser.kt:12,22` — выбор ядра по `transport.type == "xhttp"` (после нормализации;
   ничего не меняется, но теперь сюда попадает и `splithttp`).
3. `config/.../gen/Outbounds.kt:112-124` — защита: `require(transport.type in SINGBOX_TRANSPORTS)` при
   сборке sing-box-конфига, `xhttp` в этот список не входит и до `putTransport` не доходит.
4. `pc/src/configs/common/utils.cpp:50-63` — принимать оба имени (`xhttp`, `splithttp`) при выборе Xray.

**Код.**
```kotlin
private val TRANSPORT_ALIASES = mapOf("" to "tcp", "raw" to "tcp", "h2" to "http", "splithttp" to "xhttp")
internal val SINGBOX_TRANSPORTS = setOf("tcp", "ws", "quic", "grpc", "httpupgrade", "http")

internal fun transportFromQuery(query: Map<String, String>): Transport {
    var type = query["type"]?.lowercase().orEmpty()
    type = TRANSPORT_ALIASES[type] ?: type
    if (type == "tcp" && query["headerType"] == "http") type = "http"
    if (type.isEmpty()) type = "tcp"
    return Transport(type = type, /* остальное как сейчас */)
}
```
```kotlin
// transportFromQuery: неизвестный тип — исключение (его ловит LinkParser.parse:37-39)
if (type != "xhttp" && type !in SINGBOX_TRANSPORTS) {
    throw IllegalArgumentException("неизвестный транспорт «$type»")
}
```

**Кого затрагивает бросок исключения.** `transportFromQuery` вызывают `VlessParser.kt:12,22`,
`VmessParser.kt:44` и `TrojanParser` (grep `transportFromQuery`), а `LinkParser.parse` — единственная точка,
превращающая исключение в `ParseResult.Failed`. Импорт бандла (`BundleImporter.buildPreview:119-125`) зовёт
`LinkParser.parse` и `Failed` уже обрабатывает; прямых вызовов `transportFromQuery` вне парсеров нет —
проверить грепом при реализации (это же требование из L8 ревью).

**Совместимость.** Ссылки с `splithttp` перестают валить старт: они уходят в Xray-мост. Ссылки с неизвестным
транспортом теперь дают внятную ошибку импорта вместо «ядро не запустилось».

**Тест.** `LinkParserTest.kt`: `splithttp` → `Transport(type="xhttp")` и `core == XRAY`; `unknown-transport`
→ `ParseResult.Failed` с текстом; `h2` → `http`; `raw` → `tcp`. `ConfigGeneratorTest`: sing-box-конфиг не
содержит `transport.type == "xhttp"` (такой сервер идёт через мост).

**Риск.** Средний: меняется выбор ядра для ссылок, которые раньше «работали» случайно (sing-box их отвергал —
то есть не работали). Тест фиксирует таблицу.

---

## V-M05 · Правка активного профиля маршрутизации не применяется к работающему VPN
`M` · волна **W1** · оценка **M** · зависит от: V-M03 (перезапуск должен уметь падать с текстом)

**Причина.** `RouteEditScreen.kt:71-79` — Save вызывает только `vm.save()`; `RouteViewModel.kt:131-140`
обновляет БД и докачивает rule-set, но не трогает `CoreController`. Перезапуск есть только в
`RouteActivator.kt:12-16` при **смене** активного id, а кнопка активации у активной карточки скрыта
(`RouteProfilesScreen.kt:154-158`). Пользователь правит маршрут у включённого VPN и не понимает, почему
ничего не изменилось.

**Правки.**
1. `RouteViewModel.kt:131-140` (`save`) — после сохранения: если `settings.activeRouteId == savedId` и
   `controller.state.value is VpnState.Running` → `controller.restart("routing profile edited")`.
2. `service/.../CoreController.kt` — `restart` уже возвращает `Result`; ошибку показать в `RouteEditScreen`
   (`_error`), а не глотать.
3. `RouteActivator.kt:12-16` — вынести общую функцию `applyIfActive(id)`, чтобы обе точки (активация и
   сохранение) шли одним путём.

**Код.**
```kotlin
suspend fun save() {
    val s = _edit.value
    val route = RouteSpec(rules = s.rules, final = s.final, appsMode = s.appsMode, apps = s.apps)
    val entity = RouteProfileEntity(id = s.id, name = s.name, route = route, skipped = s.skipped)

    // Сначала проверяем, что конфиг вообще собирается: иначе restart остановит
    // работающий VPN и не поднимет его.
    controller.validateRoute(route).onFailure { _error.value = it.message; return }

    val savedId = if (s.id == 0L) routes.insert(entity) else { routes.update(entity); s.id }
    if (s.id == 0L) _edit.value = s.copy(id = savedId)
    ensureRuleSets(s.rules.flatMap { it.ruleSet }.distinct())

    if (settings.activeRouteId == savedId) {
        controller.restart("routing profile edited").onFailure { _error.value = it.message }
    }
}
```
```kotlin
// CoreController — сухая проверка без остановки ядра
suspend fun validateRoute(route: RouteSpec): Result<Unit> = runCatching {
    val input = genInput(route = route, ruleSetFiles = resolveCachedOnly(route))
    ConfigGenerator.generate(input)          // бросит UnsupportedRouteException при ошибке
}
```

**Совместимость.** Меняется только поведение при правке активного профиля; сохранение неактивного — как
раньше. Перезапуск идёт с тем же `serverId`, поэтому профиль сервера не меняется.

**Тест.** `RouteViewModelTest` (JVM, фейковый `CoreController`): (а) активный профиль + `Running` → `restart`
вызван один раз; (б) неактивный → не вызван; (в) `validateRoute` вернул ошибку → `restart` не вызван, ядро
не остановлено (проверяется счётчиком вызовов `stop`).

**Риск.** Средний: перезапуск ядра на каждое сохранение — заметная пауза. Митигация: сохранять только при
реальном изменении `RouteSpec` (`if (storedRoute == route) return`).

---

## V-M06 · Xray-мост теряет `spiderX` и `alpn`
`M/L` · волна **W2** · оценка **S** · зависит от: V-M09 (правка того же файла)

**Причина.** `LinkParser.kt:219-234` заполняет `alpn` и `spx`; `XrayBridge.kt:103-116` (`realitySettings` на
`:104`, `tlsSettings` на `:112`) не пишет `spiderX` и `alpn`. sing-box-путь ALPN сохраняет
(`Outbounds.kt:88-110`), ПК сохраняет оба (`xrayStreamSetting.cpp:62-65,317,352,362`) — потеря only на
Xray-мосту телефона, то есть сервер с REALITY (spiderX) или с обязательным ALPN не подключается.

**Правки.**
1. `XrayBridge.kt:104-111` — `spec.tls?.spiderX?.let { put("spiderX", it) }` в `realitySettings`.
2. `XrayBridge.kt:112-118` — `if (spec.tls?.alpn?.isNotEmpty() == true) put("alpn", buildJsonArray { ... })`
   в `tlsSettings` (Xray принимает `alpn` как массив строк).

**Код.**
```kotlin
put("realitySettings", buildJsonObject {
    put("show", false)
    spec.tls?.sni?.let { put("serverName", it) }
    spec.tls?.realityPublicKey?.let { put("publicKey", it) }
    spec.tls?.realityShortId?.let { put("shortId", it) }
    spec.tls?.spiderX?.let { put("spiderX", it) }
    put("fingerprint", spec.tls?.fingerprint?.ifEmpty { null } ?: "chrome")
})
```

**Совместимость.** Для серверов без `spx`/`alpn` JSON не меняется; golden-тесты моста обновляются
(добавляются поля только там, где они есть в ссылке).

**Тест.** `XrayBridgeTest.kt`: ссылка с `spx=/abc` и `alpn=h2,http/1.1` → в `realitySettings.spiderX == "/abc"`,
в `tlsSettings.alpn == ["h2","http/1.1"]`; golden-сравнение всего Xray-конфига.

**Риск.** Низкий.

---

## V-M07 · Room `version = 2`, но схема `2.json` не экспортирована
`L` · волна **W0** · оценка **S** · зависит от: —

**Причина.** `data/.../PhantomDatabase.kt:39-40` — `version = 2`, `exportSchema = true`, а в
`data/schemas/app.phantom.data.PhantomDatabase/` лежит только `1.json`. Миграции не проверяются, и следующая
правка схемы (например, поля из V-X06/V-X07) пойдёт «на глаз».

**Правки.**
1. Собрать проект с `room.schemaLocation` (`app/build.gradle.kts`, `ksp { arg("room.schemaLocation", "$projectDir/schemas") }`)
   и закоммитить `2.json`.
2. `app/build.gradle.kts` — тест `MigrationTestHelper` для `1 → 2` (или явная запись «поля добавлены как
   nullable, миграция не нужна»).
3. CI — шаг «schema up to date»: `git diff --exit-code app/schemas` после `assembleDebug`.

**Код.** Правок кода нет, только конфигурация и файл схемы.

**Совместимость.** Схема БД не меняется; артефакт нужен для проверки будущих миграций.

**Тест.** CI-шаг (п. 3) — регрессия ловится сама.

**Риск.** Низкий.

---

## V-M08 · DNS-сервер: `udp://`, голый IPv6 и порт без проверки
`L` · волна **W2** · оценка **S** · зависит от: —

**Причина.** `config/.../gen/Dns.kt:38` — `address.startsWith("local")` (ловит `localhost.example`); `:41-48`
не снимает схему `udp://`; `:61-70` режет голый IPv6 по последнему `:`: `2001:db8::1` → `server=""`,
`server_port=1`. Порт не проверяется по диапазону.

**Правки.**
1. `Dns.kt:38` — `address == "local"`.
2. `Dns.kt:41-48` — добавить `udp` в список схем.
3. `Dns.kt:61-70` — разбор адреса в порядке: `[v6]:port` → IPv6 с портом; `[v6]` → IPv6 без порта; несколько
   `:` без скобок → IPv6 без порта; одно `:` → `host:port`; порт `1..65535`, иначе ошибка.

**Код.**
```kotlin
private fun splitHostPort(rest: String): Pair<String, Int?> {
    if (rest.startsWith("[")) {
        val close = rest.indexOf(']')
        require(close > 0) { "некорректный IPv6: $rest" }
        val host = rest.substring(1, close)
        val port = rest.substring(close + 1).removePrefix(":").toIntOrNull()
        return host to port?.also { require(it in 1..65535) { "порт вне диапазона" } }
    }
    val colons = rest.count { it == ':' }
    if (colons > 1) return rest to null                      // голый IPv6, порта нет
    if (colons == 1) {
        val host = rest.substringBefore(':')
        val port = rest.substringAfter(':').toIntOrNull()
            ?: throw IllegalArgumentException("некорректный порт в DNS-сервере: $rest")
        require(port in 1..65535) { "порт вне диапазона: $port" }
        return host to port
    }
    return rest to null
}
```

**Совместимость.** Корректные адреса разбираются так же; битые — дают ошибку конфигурации вместо сервера `:1`.

**Тест.** `DnsTest.kt`: `udp://1.1.1.1:53`, `tls://dns.example:853`, `[2001:db8::1]:53`, `2001:db8::1`,
`local`, `localhost.example` (не `local`), `1.1.1.1:70000` (ошибка).

**Риск.** Низкий.

---

## V-M09 · VLESS `encryption` игнорируется, мост жёстко пишет `none`
`L` · волна **W2** · оценка **S** · зависит от: —

**Причина.** В мобильной модели и парсерах слова `encryption` нет; `XrayBridge.kt:81` жёстко пишет
`"encryption": "none"`. Для VLESS это почти всегда верно, но не всегда: ссылка с `encryption=none` и ссылка с
явным значением сейчас неразличимы, а при добавлении нового значения (или при экспорте в другую сторону) поле
потеряется молча.

**Правки.**
1. `config/.../model/ServerSpec.kt` — `val encryption: String? = null`.
2. `config/.../parse/VlessParser.kt` — `encryption = parsed.query["encryption"]?.ifEmpty { null }`.
3. `config/.../gen/XrayBridge.kt:81` — `put("encryption", spec.encryption ?: "none")`.
4. sing-box-путь (`Outbounds.kt`, ветка `vless`) — поле не пишется: sing-box vless не имеет `encryption`
   (всегда `none`); если `spec.encryption` не `null`/`none` — предупреждение в `warnings`.

**Код.** Три однострочные правки + предупреждение.

**Совместимость.** Старые ссылки (`encryption` отсутствует) дают `null` → `none`, как раньше. Room-схема:
поле nullable, миграция не нужна (см. V-M07 — схема всё равно пере-экспортируется).

**Тест.** `VlessParserTest`: `encryption=none` → `ServerSpec.encryption == "none"`; без параметра → `null`.
`XrayBridgeTest`: в конфиге `encryption == "none"`.

**Риск.** Низкий.

---

## V-M10 · Подписка: нет повтора через прокси на 403/451, параметры уходят после `#fragment`
`L` · волна **W6** · оценка **S** · зависит от: —

**Причина.** `sub/.../SubscriptionFetcher.kt:47-61` повторяет запрос через прокси только при `IOException`;
`HTTP 403/451` сразу превращается в `Error`. `IdentityResolver.applyUrlParams` (`:73-78`) приклеивает
`?a=b` строкой в конец — если в URL есть `#fragment`, параметры попадают **во фрагмент** и до сервера не
доходят (сервер отвечает 403, и всё это выглядит как «подписка недоступна»).

**Правки.**
1. `SubscriptionFetcher.kt:47-61` — повторять через прокси при `IOException` **и** при `resp.code in
   setOf(403, 429, 451)` (один раз, без рекурсии).
2. `IdentityResolver.kt:73-78` — собирать URL через `okhttp3.HttpUrl`: `toHttpUrl().newBuilder()
   .addQueryParameter(...).build().toString()` — параметры попадают в query до фрагмента.
3. `SubscriptionFetcher` — при отказе по коду показывать «сервер отклонил подписку (403)» вместо общего
   «HTTP 403».

**Код.**
```kotlin
fun applyUrlParams(url: String, params: List<Pair<String, String>>): String {
    if (params.isEmpty()) return url
    val builder = url.toHttpUrlOrNull()?.newBuilder() ?: return url
    params.forEach { (name, value) -> builder.addQueryParameter(name, value) }
    return builder.build().toString()
}
```
```kotlin
val response = try { direct.newCall(request).execute() }
catch (e: IOException) { return@withContext viaProxyOrError(e, request) }

if (response.code in RETRY_VIA_PROXY_CODES) {
    response.close()
    val retried = viaProxy?.newCall(request)?.execute() ?: return@withContext FetchResult.Error(...)
    return@withContext handle(retried)
}
```

**Совместимость.** URL с параметрами и без фрагмента — без изменений; с фрагментом — параметры теперь
доходят. Повтор через прокси добавляет один запрос в редком случае.

**Тест.** `SubscriptionFetcherTest` (MockWebServer): `403` + прокси доступен → второй запрос ушёл через прокси,
результат успешный; `451` без прокси → `Error` с кодом. `IdentityResolverTest`: URL с `#frag` → параметры в
query, фрагмент сохранён.

**Риск.** Низкий.

---

## V-M11 · Парсеры без диагностики: битый base64 SIP002, `alterId` вне диапазона
`L` · волна **W2** · оценка **S** · зависит от: V-M04 (общий путь `ParseResult.Failed`)

**Причина.** Битый base64 в SIP002 → `null` без объяснения (`ShadowsocksParser.kt:17-25`); `alterId` читается
без проверки диапазона (`VmessParser.kt:46`). Пользователь видит «ссылка не распознана» и не знает, что
именно не так.

**Правки.**
1. `ShadowsocksParser.kt:17-25` — отличать «не base64» от «base64, но не `method:password`»; возвращать
   `ParseResult.Failed` с причиной (через общий тип из V-M04).
2. `VmessParser.kt:46` — `alterId` только `0..65535`, иначе `Failed("alterId вне диапазона")`.
3. `LinkParser.parse` — собирать `reasons` от всех парсеров и отдавать самое конкретное сообщение.

**Код.**
```kotlin
val decoded = runCatching { String(Base64.decode(body, Base64.DEFAULT)) }.getOrNull()
    ?: return ParseResult.Failed("shadowsocks: некорректный base64 в ссылке")
val method = decoded.substringBefore(':', "")
if (method.isEmpty() || !decoded.contains(':')) return ParseResult.Failed("shadowsocks: ожидался method:password")
```

**Совместимость.** Валидные ссылки не меняются; невалидные дают текст вместо общего отказа.

**Тест.** `LinkParserTest.kt`: `ss://не-base64` → `Failed` с «base64»; `vmess` с `aid=70000` → `Failed` с
«alterId».

**Риск.** Нет.

---

## V-M12 · WireGuard: ограничение есть в коде, но не видно пользователю
`L` (не дефект) · волна **W6** · оценка **S** · зависит от: V-M04 (общий путь ошибок генератора)

**Причина.** `ConfigGenerator.kt:44,49,111` бросает `UnsupportedServerException("WireGuard не поддерживается в
этой версии")`, но импорт и хранение таких серверов штатные: пользователь добавляет WG-сервер, видит его в
списке, нажимает «подключить» — и получает отказ. Это документированное ограничение (спека 7.1), но
пользователь узнаёт о нём в худший момент.

**Правки.**
1. `app/.../servers/ServerEditScreen.kt` (и импорт ссылки) — при сохранении WG-сервера показывать
   предупреждение «WireGuard можно импортировать и хранить, но подключение в этой версии недоступно».
2. `ServerListScreen` — бейдж «не поддерживается» на карточке WG-сервера.
3. `DOCUMENTATION`/`README` — тот же текст в разделе ограничений.

**Код.** UI-правки; новой логики нет.

**Совместимость.** Поведение не меняется, меняется момент, когда пользователь узнаёт ограничение.

**Тест.** `ServerListScreenTest` (Compose/Robolectric): WG-сервер отображается с бейджем; диалог сохранения
показывает предупреждение.

**Риск.** Нет.

---

## Сводка

| ID | Волна | Оценка | Зависит от | Основная точка правки |
|---|---|---|---|---|
| V-M01 | W1 | M | — | `ConfigGenerator.kt:161-169`, `AndroidPlatform.kt:79-97`, `AppPickerScreen.kt:66-70,134-144` |
| V-M02 | W1 | M | — | `Rules.kt:29-48`, `RouteViewModel.kt:156-166`, `QuickRuleForm.kt:91-96` |
| V-M03 | W1 | L | V-M02 | `RuleSetManager.kt:31-52`, `CoreController.kt:135-150`, `Rules.kt:29-48` |
| V-M04 | W2 | M | — | `LinkParser.kt:199-212`, `VlessParser.kt:12,22`, `Outbounds.kt:112-124`, ПК `utils.cpp:50-63` |
| V-M05 | W1 | M | V-M03 | `RouteViewModel.kt:131-140`, `RouteActivator.kt:12-16` |
| V-M06 | W2 | S | V-M09 | `XrayBridge.kt:103-118` |
| V-M07 | W0 | S | — | `PhantomDatabase.kt:39-40`, `app/schemas/…/2.json` |
| V-M08 | W2 | S | — | `Dns.kt:38,41-48,61-70` |
| V-M09 | W2 | S | — | `ServerSpec.kt`, `VlessParser.kt`, `XrayBridge.kt:81` |
| V-M10 | W6 | S | — | `SubscriptionFetcher.kt:47-61`, `IdentityResolver.kt:73-78` |
| V-M11 | W2 | S | V-M04 | `ShadowsocksParser.kt:17-25`, `VmessParser.kt:46` |
| V-M12 | W6 | S | V-M04 | `ServerEditScreen.kt`, `ServerListScreen`, документация |

**Порядок внутри волны W1:** V-M02 → V-M03 → V-M05 (одна цепочка валидации и перезапуска) → V-M01.
В W2: V-M04 → V-M11 (общий путь ошибок) → V-M09 → V-M06 (один файл) → V-M08 → V-M07 (схема, в W0).

**Гейт волны:** `ConfigGeneratorTest` (все режимы `AppsMode` с пустым/частичным/полным списком, V-M01),
`RulesTest`/`RouteViewModelTest` (V-M02), `CoreControllerRuleSetTest` (V-M03), `RouteSaveRestartTest`
(androidTest, V-M05), `LinkParserTest`/`XrayBridgeTest` (V-M04, V-M06, V-M09, V-M11), `DnsTest` (V-M08).
