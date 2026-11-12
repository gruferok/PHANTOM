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

## V-M02 · Правило без условий и порт `0`/`99999` становятся catch-all
`H` · волна **W1** · оценка **M** · зависит от: —

**Причина.** `RouteViewModel.kt:166` для `PORT` пишет `port = listOfNotNull(value.toIntOrNull())`: `"abc"` и
`""` дают **пустой** список, а `"99999"` — валидный с точки зрения кода порт. `QuickRuleForm.kt:91-100`
включает кнопку по `value.isNotBlank()`, числовая клавиатура длину не ограничивает. `Rules.build`
(`gen/Rules.kt:17-69`) правило не проверяет, а `buildRuleObject` (`:71-100`) при пустом `port` выпускает
объект только с `action`+`outbound`. Ядро считает правило без условий совпадающим со **всем**
(`core/third_party/sing-box/route/rule/rule_abstract.go:54-57`) — одно недописанное правило отправляет весь
трафик в выбранный outbound.

**Правки.**
1. `config/src/main/kotlin/app/phantom/config/route/RouteSpec.kt` (там же, где `RuleSpec`) —
   `internal fun RuleSpec.hasSelector(): Boolean`, перечисляющий **все** поля-селекторы модели (список ниже).
   `name`, `action`, `outbound`, `rejectMethod`, `sniffers`, `strategy`, `invert` селекторами не считаются:
   `invert = true` без условий — это тоже «совпадает со всем».
2. `gen/Rules.kt:27-31` — в начале цикла по правилам: `if (!rule.hasSelector()) throw
   UnsupportedRouteException("правило «$label» без условий: выберите домен, IP, порт, приложение или
   rule-set")`. `Rules.build` вызывается только из `ConfigGenerator.generate` (`:54`), а тот — из
   `CoreController` внутри `try`, поэтому исключение уже доходит до пользователя как `VpnState.Failed`
   (`:143-146`); отдельного поля `failures` не нужно.
3. `gen/ConfigGenerator.kt:35-41` — объявить `UnsupportedRouteException` рядом с
   `UnsupportedServerException` (один тип на все «правило невалидно»).
4. `RouteViewModel.kt:160-167` (`buildRule`) — `PORT`: проверять диапазон, а не «что получилось»; при
   ошибке правило не добавляется, а в новое состояние `formError` пишется текст:
   `value.toIntOrNull()?.takeIf { it in 1..65535 }`, иначе `_formError.value = "Порт должен быть числом
   1…65535"`. `addQuickRule` (`:119-126`) возвращает `Boolean`, чтобы форма не закрывалась молча.
5. `QuickRuleForm.kt:91-100` — `onAdd` возвращает `Boolean`, `onDismiss()` только при `true`; валидация по
   типу: PORT — диапазон, DOMAIN/IP_CIDR — непусто и без пробелов, RULE_SET — имя из каталога.
6. `RouteEditScreen.kt` — показать `vm.formError` через существующий `LocalShowMessage` и очистить
   (тот же механизм, что `SaveOutcome` в V-M05).

**Код.**
```kotlin
// route/RouteSpec.kt — рядом с RuleSpec
internal fun RuleSpec.hasSelector(): Boolean =
    ipVersion != null || network.isNotEmpty() || protocol.isNotEmpty() ||
    domain.isNotEmpty() || domainSuffix.isNotEmpty() || domainKeyword.isNotEmpty() || domainRegex.isNotEmpty() ||
    sourceIpCidr.isNotEmpty() || sourceIpIsPrivate || ipCidr.isNotEmpty() || ipIsPrivate ||
    sourcePort.isNotEmpty() || sourcePortRange.isNotEmpty() || port.isNotEmpty() || portRange.isNotEmpty() ||
    ruleSet.isNotEmpty() || packageName.isNotEmpty() || wifiSsid.isNotEmpty() || wifiBssid.isNotEmpty()
```
```kotlin
// RouteViewModel.buildRule — PORT
QuickRuleKind.PORT -> {
    val port = value.toIntOrNull()?.takeIf { it in 1..65535 }
    if (port == null) {
        _formError.value = "Порт должен быть числом 1…65535"
        return null
    }
    RuleSpec(name = value, port = listOf(port), outbound = outbound)
}
```
```kotlin
// gen/Rules.kt, первая строка цикла
for (rule in route.rules) {
    val label = rule.name.ifEmpty { "?" }
    if (!rule.hasSelector()) throw UnsupportedRouteException("правило «$label» без условий")
    // ...
}
```

**Совместимость.** Профили с уже сохранёнными невалидными правилами не запустятся и покажут, какое правило
исправить (вместо тихого catch-all). Профили с корректными правилами не меняются. Диапазон `1…65535`
совпадает с тем, что принимает sing-box.

**Тест.** `RulesTest.kt`: правило без селекторов → `UnsupportedRouteException` с именем правила;
`port = [443]` → в JSON `port: [443]`. `RouteViewModelTest`: PORT `"99999"`, `"abc"`, `""` → правило не
добавлено, `formError` заполнен, `rules` не изменился. `QuickRuleFormTest` (или compose-тест): `onAdd`
вернул `false` → форма осталась открытой.

**Риск.** Средний: профили с «пустым» правилом, которые сейчас работают как catch-all, перестанут
запускаться. Это осознанный выбор I1 (fail-closed), и текст ошибки называет правило.

---

## V-M03 · Пропавший rule-set: правило молча выпадает, трафик уходит в `final`
`H` · волна **W1** · оценка **L** · зависит от: V-M02 (общий путь валидации)

**Причина.** `CoreController.kt:140` берёт только то, что вернул `ruleSets(names)`;
`RuleSetManager.kt:46-53` (`ensure`) скачивает **каждый** запрошенный rule-set заново и возвращает только
скачанное в этом вызове (KDoc `:39-45` это прямо разрешает), а единственная продовая реализация
(`PhantomRuntime.kt:85`) в DAO не смотрит вовсе. `Rules.kt:48-52` при отсутствующем файле пишет warning и **пропускает** правило, warnings уходят
только в `events(...)` (`CoreController.kt:148`). Итог: правило исчезает, трафик идёт в `final` — то есть
ровно то, чего пользователь не хотел, и без единого видимого сообщения.

**Правки.**
1. `service/src/main/kotlin/app/phantom/service/ruleset/RuleSetManager.kt` (рядом с классом) — новый тип
   `RuleSetResolution(files, missing)` и новый метод `resolve(names)` (ниже): сначала `dao.getByName`,
   скачивание только для отсутствующих/битых.
2. `CoreController.kt:51` — тип параметра меняется на `suspend (Collection<String>) -> RuleSetResolution`
   (сейчас `Map<String, String>`); `:140-142` использует `resolution.files`, при непустом `missing` —
   `fail("Не скачаны rule-set: …")` и ядро не запускается.
3. `PhantomRuntime.kt:85` — `ruleSets = { names -> ruleSetManager.resolve(names) }`.
4. `CoreControllerTest.kt:131` — единственный тестовый лямбда-аргумент `ruleSets =` тоже переводится на
   `RuleSetResolution` (проверено: других мест с `ruleSets =`/`ruleSets:` в дереве нет).
5. `config/.../gen/Rules.kt:29-48` — отсутствующий rule-set не «пропускать с warning», а добавлять в
   `failures` (причина та же, что в V-M02 п. 5). После п. 2 этот путь недостижим из `CoreController` и
   остаётся защитой в глубину.
6. Швы `ensureRuleSets` в `RouteViewModel.kt:48` и `ImportViewModel.kt:69` **не трогаем**: это «скачать при
   сохранении/импорте», они не решают, запускать ли ядро, и тип `Map<String, String>` там уместен.

**Код.**
```kotlin
data class RuleSetResolution(
    val files: Map<String, String> = emptyMap(),
    val missing: List<String> = emptyList(),
)

/** Like [ensure], but a name already on disk is not downloaded again, and what stayed missing is reported. */
suspend fun resolve(names: Collection<String>): RuleSetResolution = withContext(Dispatchers.IO) {
    val files = mutableMapOf<String, String>()
    val missing = mutableListOf<String>()
    for (name in names) {
        val cached = dao.getByName(name)
        val usable = cached?.takeIf { it.lastError == null }?.localPath?.takeIf { File(it).exists() }
        val url = RuleSetCatalog.urlOf(name)
        val path = usable ?: url?.let { download(name, it) }
        if (path != null) files[name] = path else missing += name
    }
    RuleSetResolution(files, missing)
}
```
```kotlin
// CoreController.startLocked (было: val files = if (names.isEmpty()) emptyMap() else ruleSets(names))
val resolution = if (names.isEmpty()) RuleSetResolution() else ruleSets(names)
if (resolution.missing.isNotEmpty()) {
    return fail("Не скачаны rule-set: ${resolution.missing.joinToString(", ")}. Проверьте сеть или удалите правило")
}
input = base.copy(ruleSetFiles = resolution.files, generation = 1, bridgeSecret = newSecret())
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

**Причина.** `RouteEditScreen.kt:66-76` — Save вызывает только `vm.save()`; `RouteViewModel.kt:131-139`
обновляет БД и докачивает rule-set, но не трогает `CoreController`. Перезапуск есть только в
`RouteActivator.kt:12-16` при **смене** активного id, а кнопка активации у активной карточки скрыта
(`RouteProfilesScreen.kt:154-158`). Пользователь правит маршрут у включённого VPN и не понимает, почему
ничего не изменилось.

Вторая половина проблемы — **как** перезапускать. `CoreController.restartLocked` (`:125-128`) сначала
вызывает `core.stop()`, и только потом `startLocked` собирает конфиг (`:131-145`). Любая ошибка сборки
(пропавший rule-set из V-M03, неподдерживаемый транспорт из V-M04) оставляет пользователя без VPN, хотя
до правки всё работало. Поэтому «просто позвать `restart()`» — недостаточно: сборку надо вынести вперёд.

**Правки.**
1. `service/.../CoreController.kt` — вынести сборку в `prepare(serverId, autoModeId)` (возвращает
   `Result<Prepared>`; `Prepared` = готовые `input`, `config` и id). `restartLocked` сначала `prepare`, и
   только при успехе — `core.stop()` и запуск; при ошибке ядро не трогается и возвращается `rejected(...)`
   (метод уже есть, `:186-191`). `startLocked` переиспользует `prepare`, чтобы путь был один.
2. `RouteViewModel.kt:131-139` (`save`) — после сохранения: если `activeRouteId.value == savedId` и
   `controller.state.value is VpnState.Running` → `controller.restart("routing profile edited")`. Проверять
   активность по `activeRouteId.value` (StateFlow, `:55-56`), а не по `settings.activeRouteId` — это `Flow`,
   сравнение с ним не компилируется.
3. `RouteViewModel` — новый `StateFlow<SaveOutcome?>`, чтобы ошибка перезапуска дошла до экрана:
   `Saved | RestartFailed(message) | Failed(message)`.
4. `RouteActivator.kt:12-16` — общая точка: `reapply(settings, controller, id)` = «сделать активным и
   перезапустить, если запущено»; `activate` и `save` идут через неё.
5. `RouteEditScreen.kt:66-76` — `onClick = { vm.save() }` без немедленного `showMessage(msgSaved)`; показ
   сообщения — по `SaveOutcome` через существующий `LocalShowMessage`, иначе пользователь увидит «Сохранено»
   даже когда перезапуск упал.

**Код (ядро).**
```kotlin
private class Prepared(
    val serverId: Long,
    val autoModeId: Long?,
    val input: GenerateInput,
    val config: GeneratedConfig,
)

private suspend fun prepare(serverId: Long, autoModeId: Long?): Result<Prepared> = runCatching {
    val base = gen(serverId) ?: throw CoreException("сервер $serverId не найден")
    val names = base.route.rules.flatMap { it.ruleSet }.distinct()
    val resolution = if (names.isEmpty()) RuleSetResolution() else ruleSets(names)
    if (resolution.missing.isNotEmpty()) throw CoreException("Не скачаны rule-set: ${resolution.missing.joinToString()}")
    val input = base.copy(ruleSetFiles = resolution.files, generation = 1, bridgeSecret = newSecret())
    Prepared(serverId, autoModeId, input, generateWithFreePorts(input))
}

private suspend fun restartLocked(serverId: Long, autoModeId: Long?): Result<Unit> {
    // Сборка — до остановки: плохой конфиг оставляет работающий VPN как есть.
    val prepared = prepare(serverId, autoModeId).getOrElse { return rejected(it.message ?: it.toString()) }
    withContext(io) { core.stop() }
    current = null
    return launch(prepared)
}
```
**Код (телефон).**
```kotlin
fun save() {
    viewModelScope.launch {
        val s = _edit.value
        val route = RouteSpec(rules = s.rules, final = s.final, appsMode = s.appsMode, apps = s.apps)
        val entity = RouteProfileEntity(id = s.id, name = s.name, route = route, skipped = s.skipped)
        val savedId = if (s.id == 0L) routes.insert(entity) else { routes.update(entity); s.id }
        if (s.id == 0L) _edit.value = s.copy(id = savedId)
        ensureRuleSets(s.rules.flatMap { it.ruleSet }.distinct())

        _outcome.value = when {
            activeRouteId.value != savedId -> SaveOutcome.Saved
            controller.state.value !is VpnState.Running -> SaveOutcome.Saved
            else -> controller.restart("routing profile edited")
                .fold({ SaveOutcome.Saved }, { SaveOutcome.RestartFailed(it.message ?: it.toString()) })
        }
    }
}
```

**Совместимость.** Сохранение неактивного профиля не меняется. Для активного при запущенном VPN
добавляется перезапуск — то же, что уже происходит при активации (`RouteActivator`). Порядок «собрать,
потом остановить» не меняет успешный путь: там `core.stop()` и раньше шёл первым.

**Тест.** `RouteSaveRestartTest` (R4, JVM, фейковый `CoreStarter`): сохранение активного профиля при
`Running` → `stop()` и `start()` вызваны; сохранение неактивного → ни одного вызова; перезапуск упал →
`SaveOutcome.RestartFailed`, `state` остаётся `Running`. `CoreControllerTest`: `restart` с падающим
`prepare` (rule-set отсутствует) → `core.stop()` **не вызывался**, состояние `Running` сохранено —
это регрессия на порядок из п. 1.

**Риск.** Средний: меняется порядок операций в `CoreController` (самый нагруженный путь). Митигация —
один тест ровно на «плохой конфиг не останавливает ядро» и то, что `prepare` не имеет побочных эффектов,
кроме чтения DAO и скачивания rule-set.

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
```kotlin
// tlsSettings: Xray принимает alpn массивом строк, как sing-box
if (spec.tls?.alpn?.isNotEmpty() == true) {
    put("alpn", buildJsonArray { spec.tls.alpn.forEach { add(it) } })
}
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
1. Собрать проект и закоммитить `2.json`: `room.schemaLocation` уже настроен — `data/build.gradle.kts:24`
   (`arg("room.schemaLocation", "$projectDir/schemas")`), схема лежит в
   `data/schemas/app.phantom.data.PhantomDatabase/`, там сейчас только `1.json`.
2. `data/build.gradle.kts` (там же, где `room.schemaLocation`) — тест `MigrationTestHelper` для `1 → 2` (или явная запись «поля добавлены как
   nullable, миграция не нужна»).
3. CI — шаг «schema up to date»: `git diff --exit-code data/schemas` после `assembleDebug`.

**Код.** Правок кода нет, только конфигурация и файл схемы.

**Совместимость.** Схема БД не меняется; артефакт нужен для проверки будущих миграций.

**Тест.** CI-шаг (п. 3) — регрессия ловится сама.

**Риск.** Низкий.

---

## V-M08 · DNS-сервер: `udp://`, голый IPv6 и порт без проверки
`L` · волна **W2** · оценка **S** · зависит от: —

**Что проверено.** `config/.../gen/Dns.kt:37-70` (`dnsServerObject`): `:37-38` — `address.startsWith("local")`
(отсекает по префиксу, так что `localhost.localdomain` тоже станет `local`); `:40-48` — список схем
`tcp, tls, quic, https, h3`, схемы `udp` в нём нет, поэтому `udp://1.1.1.1` уезжает в `server` целиком;
`:56-66` — `lastIndexOf(':')`, и порт принимается любой (`p != null`), без диапазона.

**Уточнение к карточке.** Пример с пустым `server` неверен: для `2001:db8::1` `lastIndexOf(':')` попадает на
второе двоеточие пары, `rest.substring(colon + 1)` = `"1"` → получается `server = "2001:db8:"`,
`server_port = 1`. То есть хост обрезан по последнему октету, а номер октета стал портом — невалидная пара
уезжает в ядро молча. Для `2606:4700::1111` — `server = "2606:4700:"`, `server_port = 1111`.

**Правки.**
1. `Dns.kt:38` — `address == "local"`.
2. `Dns.kt:41-48` — добавить `udp` в список схем.
3. `Dns.kt:56-66` — разбор адреса в порядке: `[v6]:port` → IPv6 с портом; `[v6]` → IPv6 без порта; несколько
   `:` без скобок → IPv6 без порта; одно `:` → `host:port`; порт `1..65535`, иначе ошибка. Ошибка — не
   исключение из генератора, а запись в `warnings` (`GeneratedConfig.warnings` уже существует), иначе одно
   поле настроек валит запуск VPN.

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

**Причина.** Парсеры возвращают `ServerSpec?`, и `null` означает сразу всё: «не наша схема», «битый
base64», «нет `method:password`». `LinkParser.parse` (`:36-41`) превращает `null` в общее
`"unsupported or malformed $scheme link"`, а **исключение** — в `ParseResult.Failed` с текстом исключения.
Значит диагностику можно добавить, не меняя ни одной сигнатуры: достаточно бросать в местах, где причина
известна. Таких мест два: битый base64 SIP002 (`ShadowsocksParser.kt:18-20`) и `alterId` без проверки
диапазона (`VmessParser.kt:46`).

**Правки.**
1. `ShadowsocksParser.kt:18-20` — `decodeBase64(parsed.username) ?: throw IllegalArgumentException(
   "shadowsocks: некорректный base64 в ссылке")`; `idx < 0` → `"shadowsocks: ожидался method:password"`.
2. `VmessParser.kt:46` — `alterId` только `0..65535`, иначе `IllegalArgumentException("vmess: alterId вне
   диапазона")`.
3. `LinkParser.parse:36-41` — **не менять**: он уже отдаёт `Failed(link, e.message)`; это и есть причина,
   по которой хватает `throw`. Сигнатуры парсеров (`ServerSpec?`) остаются как есть, `parseByScheme` —
   тоже.
4. `LinkParserTest` — добавить негативные кейсы с проверкой **текста** причины, а не только `Failed`.

**Код.**
```kotlin
// ShadowsocksParser.parse — внутри ветки traditional-формы
val decoded = decodeBase64(parsed.username)
    ?: throw IllegalArgumentException("shadowsocks: некорректный base64 в ссылке")
val idx = decoded.indexOf(':')
if (idx < 0) throw IllegalArgumentException("shadowsocks: ожидался method:password")
```
```kotlin
// VmessParser.parse
val alterId = field("aid")?.toIntOrNull() ?: 0
if (alterId !in 0..65535) throw IllegalArgumentException("vmess: alterId вне диапазона ($alterId)")
```

**Совместимость.** Валидные ссылки не меняются: новый код выполняется только там, где раньше возвращался
`null`. Важно, что `decodeBase64` — общий хелпер из `LinkParser.kt:79-86` (`java.util.Base64`), а не
`android.util.Base64`: тесты парсеров идут на JVM и андроидный класс в них недоступен.

**Тест.** `LinkParserTest.kt`: `ss://не-base64` → `Failed` с «base64»; `ss://` с base64 без `:` → «method:password»;
`vmess` с `aid=70000` → «alterId»; валидные ссылки — по-прежнему `Ok`.

**Риск.** Нет: меняются только ветки, которые раньше давали `null`.

---

## V-M12 · WireGuard: отказ виден — но только в момент подключения
`L` (не дефект) · волна **W6** · оценка **S** · зависит от: V-M04

**Что проверено (и почему прежняя редакция неверна).** Карточка утверждала, что пользователь «получает отказ»
без объяснения и что предупреждать надо в `ServerEditScreen`/`ServerListScreen`. Проверка:
1. Сообщение **доходит до пользователя**: `service/.../CoreController.kt:143-146` ловит любое исключение
   старта, включая `UnsupportedServerException`, и отдаёт `fail(e.message)` — а `e.message` и есть
   `"WireGuard не поддерживается в этой версии"` (`config/.../gen/ConfigGenerator.kt:44`). В авторежиме
   то же исключение превращается в `RejectReason.Unsupported` (`service/.../AutoModeBridge.kt:56-61`) и
   показывается в списке непригодных серверов.
2. Экранов, названных в карточке, **не существует**: на телефоне нет `ServerEditScreen.kt` и
   `ServerListScreen.kt`. Серверы приходят из подписок и ссылок; список — `ui/servers/ServersScreen.kt:75`
   и строка `ui/servers/ServerRow.kt:44-60`; импорт — `ui/importer/ImportViewModel.kt`,
   `ImportPreviewScreen.kt`. Сервер вручную не редактируется, поэтому «предупреждение при сохранении»
   некуда вешать.

**Причина (переформулирована).** Дефекта в поведении нет — есть дефект момента: пользователь узнаёт
ограничение, только нажав «подключить» (или дождавшись авторежима). Это ровно то, что карточка и называет
`L`-не-дефектом; ценность правки — в переносе знания на два шага раньше, а не в «исправлении отказа».

**Правки.**
1. `ui/servers/ServerRow.kt:44-60` — бейдж «WG · только хранение» для `server.protocol == "wireguard"`
   (строка уже принимает `verdicts`/`markers`, новый параметр не нужен).
2. `ui/importer/ImportPreviewScreen.kt` — при предпросмотре пакета/подписки, где есть WG-серверы, одна
   строка-предупреждение с тем же текстом, что в исключении (одна константа, не второй литерал).
3. `DOCUMENTATION`/`README` — раздел ограничений: WG импортируется и хранится, подключение в v1
   недоступно; там же — почему (sing-box 1.13 убрал outbound, `ConfigGenerator.kt:34-37`).
4. Текст исключения не менять: он уже user-facing и на него опираются `CoreController` и `AutoModeBridge`.

**Код.** UI-правки; новой логики нет.

**Совместимость.** Поведение не меняется, меняется момент, когда пользователь узнаёт ограничение.

**Тест.** `ServerRowTest` (уже существует для случая имени в 4000 символов): WG-сервер рисует бейдж;
`ImportPreviewScreen` с WG-сервером содержит предупреждение; `ConfigGeneratorTest` продолжает ждать
`UnsupportedServerException` с текущим текстом.

**Риск.** Нет.

---

## Сводка

| ID | Волна | Оценка | Зависит от | Основная точка правки |
|---|---|---|---|---|
| V-M01 | W1 | M | — | `ConfigGenerator.kt:161-169`, `AndroidPlatform.kt:79-97`, `AppPickerScreen.kt:66-70,134-144` |
| V-M02 | W1 | M | — | `route/RouteSpec.kt`, `gen/Rules.kt:27-31`, `gen/ConfigGenerator.kt:35-41`, `RouteViewModel.kt:160-167`, `QuickRuleForm.kt:91-100` |
| V-M03 | W1 | L | V-M02 | `RuleSetManager.kt:46-53`, `CoreController.kt:51,140`, `PhantomRuntime.kt:85`, `Rules.kt:48-52` |
| V-M04 | W2 | M | — | `LinkParser.kt:199-212`, `VlessParser.kt:12,22`, `Outbounds.kt:112-124`, ПК `utils.cpp:50-63` |
| V-M05 | W1 | M | V-M03 | `RouteViewModel.kt:55,131-139`, `RouteActivator.kt:12-16`, `CoreController.kt:125-145`, `RouteEditScreen.kt:66-76` |
| V-M06 | W2 | S | V-M09 | `XrayBridge.kt:103-118` |
| V-M07 | W0 | S | — | `PhantomDatabase.kt:39-40`, `data/build.gradle.kts:24`, `data/schemas/…` |
| V-M08 | W2 | S | — | `Dns.kt:37-38, 40-48, 56-66` |
| V-M09 | W2 | S | — | `ServerSpec.kt`, `VlessParser.kt`, `XrayBridge.kt:81` |
| V-M10 | W6 | S | — | `SubscriptionFetcher.kt:47-61`, `IdentityResolver.kt:73-78` |
| V-M11 | W2 | S | V-M04 | `ShadowsocksParser.kt:17-25`, `VmessParser.kt:46`, `LinkParser.kt:36-41, 79-86` |
| V-M12 | W6 | S | V-M04 | `ServerRow.kt:44-60`, `ImportPreviewScreen.kt`, `ConfigGenerator.kt:34-44` (текст не менять) |

**Порядок внутри волны W1:** V-M02 → V-M03 → V-M05 (одна цепочка валидации и перезапуска) → V-M01.
В W2: V-M04 → V-M11 (общий путь ошибок) → V-M09 → V-M06 (один файл) → V-M08 → V-M07 (схема, в W0).

**Гейт волны:** `ConfigGeneratorTest` (все режимы `AppsMode` с пустым/частичным/полным списком, V-M01),
`RulesTest`/`RouteViewModelTest` (V-M02), `CoreControllerRuleSetTest` (V-M03), `RouteSaveRestartTest`
(androidTest, V-M05), `LinkParserTest`/`XrayBridgeTest` (V-M04, V-M06, V-M09, V-M11), `DnsTest` (V-M08).
