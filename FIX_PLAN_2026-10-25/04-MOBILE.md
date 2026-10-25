# D. Телефон: маршрутизация, конфиг, LAN, подписки (V-M01…V-M12)

Пути — от `SOURCE_CODE/mobile/`. Тесты: `./gradlew :config:testDebugUnitTest`, `:sub:testDebugUnitTest`
(JVM), `:service:connectedDebugAndroidTest` (эмулятор/устройство). `N1` (зависание старта на загрузке
rule-set) — в `08-NEW-FINDINGS.md`, но правится вместе с V-M03.

**Порядок внутри W1:** V-M01 → V-M02 → V-M03 + N1 → V-M05. Остальные (V-M04, V-M06…V-M12) — W2/W6.

---

#### V-M01 · `ONLY` из одного PHANTOM превращается в «весь трафик, кроме PHANTOM»
`H` · волна **W1** · оценка **M**

**Причина.** `AppPickerScreen.kt:66-70,134-144` показывает в списке сам PHANTOM;
`ConfigGenerator.kt:161-169` пишет выбранное в `include_package`; `AndroidPlatform.kt:79-97` первым делом
выбрасывает собственный пакет из include, и если список опустел — уходит в ветку
`addDisallowedApplication(exclude + self)`. Итог: allow-list из одного себя превращается в deny-list из
одного себя = захват **всего** трафика.

**Правки.**
1. `service/src/main/kotlin/app/phantom/service/AndroidPlatform.kt:79-97` — запретить неявный переход
   «allow → deny»: если `includePackage` был непуст и после фильтра пуст, это ошибка, а не другой режим.
2. `config/src/main/kotlin/app/phantom/config/gen/ConfigGenerator.kt:161-170` — фильтровать `ownPackage` из
   `include`; если после фильтра пусто — не выпускать `include_package` и писать предупреждение в
   `GeneratedConfig.warnings`.
3. `app/.../ui/route/AppPickerScreen.kt:66-70,134-144` — не показывать свой пакет в списке (он не может быть
   частью туннеля), а если он пришёл из старого профиля — отфильтровывать при отображении и сохранении.
4. `app/.../ui/route/RouteViewModel.kt:125-140` (`setApps`) — вычищать `context.packageName`.

**Код.**
```kotlin
// AndroidPlatform.kt
val include = options.includePackage.toList()
if (include.isNotEmpty()) {
    val usable = include.filter { it != service.packageName }
    if (usable.isEmpty()) {
        // ALLOW-список, состоящий только из нас самих, — это «не отправлять ничего»,
        // а не «отправить всё, кроме нас». Молча менять смысл нельзя.
        throw IOException("allow-list приложений пуст после исключения PHANTOM")
    }
    usable.forEach { name -> runCatching { builder.addAllowedApplication(name) }
        .onFailure { Log.w(TAG, "include_package: $name is not installed") } }
} else {
    (options.excludePackage.toList() + service.packageName).distinct().forEach { name ->
        runCatching { builder.addDisallowedApplication(name) }
            .onFailure { Log.w(TAG, "exclude_package: $name is not installed") }
    }
}
```
```kotlin
// ConfigGenerator.kt, buildTun
val requested = input.route.apps.filter { it != input.ownPackage }
val onlyThese = input.route.appsMode == AppsMode.ONLY && requested.isNotEmpty()
if (input.route.appsMode == AppsMode.ONLY && requested.isEmpty()) {
    // сюда попадает только «ONLY = [PHANTOM]»; фиксируем это в предупреждениях
    warnings += "Маршрут «только выбранные приложения»: ни одно приложение не выбрано, захват выключен"
}
```
(`warnings` уже есть в `buildTun`? Нет — `buildTun` приватный без списка предупреждений; прокинуть
`MutableList<String>` из `generate()`, строка 54.)

**Совместимость.** Старые профили с `ONLY = [self]` перестают захватывать трафик и показывают предупреждение
(раньше — захватывали всё). Это и есть исправление; в релиз-нотах отметить.

**Тест.** `config/src/test/.../gen/ConfigGeneratorTest.kt` — новый кейс (закрывает и **N5**):
```kotlin
@Test fun onlyModeWithOwnPackageAloneEmitsNoAllowList() {
    val c = gen("vless-reality-vision.txt", route = RouteSpec(
        rules = emptyList(), appsMode = AppsMode.ONLY, apps = listOf(OWN_PACKAGE)))
    val tun = obj(c.singbox)["inbounds"]!!.jsonArray[0].jsonObject
    assertNull(tun["include_package"])
    assertTrue(c.warnings.any { it.contains("захват выключен") })
}
```
`service/src/androidTest/.../VpnServiceTest.kt` — кейс «include_package = [ownPackage]» → `establish()` не
вызывается, сервис сообщает ошибку (не открывает туннель).

**Риск.** Средний: пользователь, который сознательно хотел «только PHANTOM в туннеле», получит отказ.
Это правильное поведение (VPN без трафика бессмысленен), но текст ошибки должен предлагать выбор приложений.

---

#### V-M02 · Невалидный порт в быстром правиле → catch-all
`H` · волна **W1** · оценка **M**

**Причина.** `RouteViewModel.kt:156-166` строит `port = listOfNotNull(value.toIntOrNull())`;
`QuickRuleForm.kt:91-96` включает кнопку по `isNotBlank()`; `Rules.kt:71-99` при пустом `port` выпускает
объект только с `action`+`outbound`; `core/.../rule_abstract.go:54-57` — `len(allItems)==0 ⇒ Match=true`,
то есть правило без условий ловит всё.

**Правки.**
1. `app/.../ui/route/RouteViewModel.kt:156-166` — валидация порта: 1…65535, иначе правило не добавляется,
   а в UI уходит сообщение (добавить `MutableStateFlow<String?> error`).
2. `app/.../ui/route/QuickRuleForm.kt:86-100` — `enabled = isValid(kind, value)`; для PORT — числовой
   диапазон, для остальных — непустая строка после trim.
3. `config/.../gen/Rules.kt:27-55` — правило без единого селектора не выпускается, а прерывает построение
   (I1). Плюс валидация диапазонов портов.
4. `config/.../route/RouteSpec.kt:7-16` — метод `RuleSpec.hasSelector(): Boolean` (единый список полей).
5. `sub/.../bundle/BundleImporter.kt:223-246` — использовать тот же `hasSelector()` при применении бандла
   (см. V-B05).

**Код.**
```kotlin
// RouteSpec.kt
fun RuleSpec.hasSelector(): Boolean =
    ipVersion != null || network.isNotEmpty() || protocol.isNotEmpty() || domain.isNotEmpty() ||
    domainSuffix.isNotEmpty() || domainKeyword.isNotEmpty() || domainRegex.isNotEmpty() ||
    sourceIpCidr.isNotEmpty() || sourceIpIsPrivate || ipCidr.isNotEmpty() || ipIsPrivate ||
    sourcePort.isNotEmpty() || sourcePortRange.isNotEmpty() || port.isNotEmpty() ||
    portRange.isNotEmpty() || ruleSet.isNotEmpty() || packageName.isNotEmpty() ||
    wifiSsid.isNotEmpty() || wifiBssid.isNotEmpty()
```
```kotlin
// Rules.kt, начало цикла
if (!rule.hasSelector()) {
    warnings += "rule «$label»: нет ни одного условия — правило не выпущено"
    continue
}
if (rule.port.any { it !in 1..65535 }) {
    warnings += "rule «$label»: порт вне диапазона 1…65535"
    continue
}
```
```kotlin
// RouteViewModel.kt: buildRule меняет тип на RuleSpec?
private fun buildRule(kind: QuickRuleKind, value: String, outbound: String): RuleSpec? = when (kind) {
    /* … остальные ветки как сейчас … */
    QuickRuleKind.PORT -> value.trim().toIntOrNull()?.takeIf { it in 1..65535 }
        ?.let { RuleSpec(name = value, port = listOf(it), outbound = outbound) }
}

// addQuickRule
fun addQuickRule(kind: QuickRuleKind, value: String, outbound: String) {
    if (value.isBlank()) return
    val rule = buildRule(kind, value.trim(), outbound)
    if (rule == null) { _error.value = "Порт должен быть числом от 1 до 65535"; return }
    /* … вставка как сейчас … */
}
```

**Совместимость.** Правила, уже сохранённые пустыми (например, из старого бандла), начнут пропускаться с
предупреждением — трафик перестанет уходить в catch-all. Требуется миграция-предупреждение: при загрузке
профиля в редакторе показывать «правило без условий будет пропущено».

**Тест.** `config/src/test/.../gen/RulesTest.kt` (новый): правило `RuleSpec(action="route", outbound="direct")`
→ `rules` пуст, `warnings` непуст, `final` не изменён. `RouteViewModelTest` (JVM, с фейками):
`addQuickRule(PORT, "70000")` → правил не добавилось, `error != null`.

**Риск.** Средний: правило, у которого *все* условия в порядке, но пользователь ожидал «пустое = всё»,
перестанет работать. Такого сценария в UI нет (форма требует значение).

---

#### V-M03 · Пропавший rule-set молча выкидывает правило
`H` · волна **W1** · оценка **L** · зависит от: N1 (правится вместе)

**Причина.** `CoreController.kt:128-150` берёт только то, что вернул `ruleSets(names)`;
`RuleSetManager.ensure` (`:31-52`) качает **каждый раз** и возвращает только скачанное в этом вызове; в DAO
никто не смотрит. `Rules.kt:29-33` правило с отсутствующим rule-set пропускает с warning'ом, а warnings
уходят только в `events(...)`. Итог: без сети правило исчезает, трафик идёт в `final`.

**Правки.**
1. `service/.../ruleset/RuleSetManager.kt:40-53` — новый `resolve(names): RuleSetResolution`:
   сначала DAO + существующий файл, потом скачивание; возвращает `files` и `missing`.
   `ensure` остаётся обёрткой (`resolve(names).files`) для UI-путей.
2. `service/.../CoreController.kt:51` — тип зависимости: `suspend (Collection<String>) -> RuleSetResolution`.
3. `service/.../CoreController.kt:136-146` — при `missing.isNotEmpty()` — `fail(...)` с перечнем, старт не
   продолжается.
4. `service/.../PhantomRuntime.kt:85` — подключить `resolve`.
5. `app/.../ui/route/RouteViewModel.kt:178`, `app/.../ui/importer/ImportViewModel.kt:220` — обёртка `ensure`.
6. `app/.../ui/home/HomeViewModel.kt` (кнопка включения) — при `VpnState.Failed` с текстом про rule-set
   предложить «Скачать и включить снова» (повторный `start`).
7. `config/.../RuleSetCatalog.kt:17` — URL-значения rule-set (`urlOf → null`) остаются **вне охвата** этой
   волны; в `Rules.kt:54-66` для такого имени писать warning «rule-set по URL не поддержан» (сейчас
   молчание).

**Код.**
```kotlin
data class RuleSetResolution(val files: Map<String, String>, val missing: List<String>)

suspend fun resolve(names: Collection<String>): RuleSetResolution = withContext(Dispatchers.IO) {
    val files = LinkedHashMap<String, String>()
    val missing = mutableListOf<String>()
    for (name in names) {
        val cached = dao.getByName(name)?.localPath?.takeIf { it.isNotEmpty() && File(it).exists() }
        if (cached != null) { files[name] = cached; continue }   // файл уже есть — сеть не нужна
        val url = RuleSetCatalog.urlOf(name)
        val path = url?.let { download(name, it) }
        if (path == null) missing += name else files[name] = path
    }
    RuleSetResolution(files, missing)
}
```
```kotlin
// CoreController.startLocked
val resolution = if (names.isEmpty()) RuleSetResolution(emptyMap(), emptyList()) else ruleSets(names)
if (resolution.missing.isNotEmpty()) {
    return fail("Не скачаны rule-set: ${resolution.missing.joinToString(", ")}. " +
                "Проверьте сеть и повторите включение.")
}
input = base.copy(ruleSetFiles = resolution.files, generation = 1, bridgeSecret = newSecret())
```

**Совместимость.** Старт без сети может теперь не состояться — это цель (I1). Файлы, уже лежащие в
`ruleSetDir`, используются без сети, поэтому обычный сценарий «скачали один раз» не деградирует.

**Тест.** `service/src/test/.../RuleSetResolveTest.kt` (JVM с фейковым DAO и загрузчиком):
1. файл есть в DAO и на диске → `files` содержит путь, загрузчик не вызван;
2. файла нет, загрузка успешна → `files`;
3. загрузка падает → `missing` непуст;
4. `CoreController.start` при `missing` → `VpnState.Failed` с текстом, `core.start` **не** вызван.

**Риск.** Высокий по UX, низкий по данным. Митигация: п. 6 (повторный запуск кнопкой) и текст с именами
rule-set.

---

#### V-M04 · `splithttp` не нормализуется → ядро не стартует
`H/M` · волна **W2** · оценка **M**

**Причина.** `LinkParser.kt:199-212` нормализует только `""`/`raw`/`h2`/`headerType=http`; `Outbounds.kt:112-124`
пишет `transport.type` как есть; sing-box принимает только `http,ws,quic,grpc,httpupgrade`
(`option/v2ray_transport.go:11`, `:62-64` → `unknown transport type`); `VlessParser.kt:12,22` отправляет в Xray
только `xhttp`. Значит `splithttp` (прежнее имя XHTTP) уезжает в sing-box и валит старт.
На ПК то же: `configs/common/utils.cpp:49-62` (`useXrayVless`) сравнивает `type == "xhttp"`.

**Правки.**
1. `config/.../parse/LinkParser.kt:196-213` — таблица нормализации + белый список.
2. `config/.../parse/VlessParser.kt:12` — `xrayOnlyTransports = setOf("xhttp", "splithttp")` (после
   нормализации достаточно `xhttp`, но оставить оба для устойчивости).
3. `config/.../gen/Outbounds.kt:112-137` — защита: неизвестный тип не выпускается (внутренний `require`,
   ловится тестом), т.к. парсер уже нормализовал.
4. `SOURCE_CODE/pc/src/configs/common/utils.cpp:49-62` — `type == "xhttp" || type == "splithttp"`.
5. `SOURCE_CODE/pc/src/configs/outbounds/xrayStreamSetting.cpp` — писать `network` = `xhttp` для обоих.

**Код.**
```kotlin
private val singBoxTransports = setOf("tcp", "http", "ws", "quic", "grpc", "httpupgrade")

internal fun transportFromQuery(query: Map<String, String>): Transport {
    var type = query["type"]?.trim()?.lowercase() ?: ""
    if (type.isEmpty() || type == "raw") type = "tcp"
    when (type) {
        "h2" -> type = "http"
        "splithttp" -> type = "xhttp"          // прежнее имя XHTTP (Xray-only)
        "tcp" -> if (query["headerType"] == "http") type = "http"
    }
    if (type !in singBoxTransports && type != "xhttp") {
        // Неизвестный транспорт — ошибка с диагностикой, а не конфиг, который не запустится.
        throw IllegalArgumentException("unknown transport type: $type")
    }
    return Transport(type = type, path = …, host = …, serviceName = …, mode = …, extra = …)
}
```

**Совместимость.** Ссылки с `splithttp` перестают валить старт: они уходят в Xray-мост. Ссылки с неизвестным
транспортом теперь дают внятную ошибку импорта вместо «ядро не запустилось».

**Кого затрагивает бросок исключения.** `transportFromQuery` вызывают `VlessParser.kt:20`, `VmessParser.kt:44`,
`TrojanParser` (грепом `transportFromQuery`), а также `LinkParser.parse:29-32` как единственная точка, которая
превращает исключение в `ParseResult.Failed`. Импорт бандла (`BundleImporter.buildPreview:119-125`) вызывает
`LinkParser.parse` и уже обрабатывает `Failed` — правок не требует; прямых вызовов `transportFromQuery` вне
парсеров нет (проверить грепом при реализации).

**Тест.** `config/src/test/.../parse/LinkParserTest.kt`: `type=splithttp` → `transport.type == "xhttp"`,
`core == XRAY`; `type=xtls` → `ParseResult.Failed` с текстом `unknown transport type`. Голдены
`config/src/test/resources/golden/vless-xhttp-*.xray.json` подтверждают, что Xray-путь собирается.

**Риск.** Низкий; проверить, что PC-путь (`xrayStreamSetting`) не пишет `splithttp` в конфиг Xray.

---

#### V-M05 · Правки активного профиля не применяются к работающему VPN
`M` · волна **W1** · оценка **M** · зависит от: V-M03 (иначе рестарт упадёт на незакэшированных rule-set)

**Причина.** `RouteEditScreen.kt:71-79` вызывает только `vm.save()`; `RouteViewModel.kt:131-140` обновляет
БД/rule-set'ы и не трогает `CoreController`; перезапуск есть только в `RouteActivator.kt:12-16` при **смене**
активного id, а кнопка активации у активной карточки скрыта (`RouteProfilesScreen.kt:154-158`).

**Правки.**
1. `app/.../ui/route/RouteViewModel.kt:131-140` (`save`) — после сохранения: если `savedId` активен и VPN
   работает, `controller.restart("routing profile edited")`.
2. `app/.../ui/route/RouteEditScreen.kt:71-79` — показывать ход перезапуска (индикатор) и результат
   (`VpnState.Failed` → сообщение), не просто «Сохранено».
3. `app/.../ui/route/RouteProfilesScreen.kt:154-158` — для активного профиля показывать кнопку
   «Применить изменения» (тот же `restart`), не скрывать действие.

**Код.**
```kotlin
fun save() = viewModelScope.launch {
    val s = _edit.value
    val route = RouteSpec(rules = s.rules, final = s.final, appsMode = s.appsMode, apps = s.apps)
    val savedId = if (s.id == 0L) routes.insert(RouteProfileEntity(name = s.name, route = route, skipped = s.skipped))
                  else { routes.update(RouteProfileEntity(id = s.id, name = s.name, route = route, skipped = s.skipped)); s.id }

    // Сначала убеждаемся, что новый маршрут вообще собирается: правило с пропавшим
    // rule-set или перевёрнутый allow-list должны провалить сохранение, а не убить
    // работающий VPN. restart() останавливает ядро до сборки конфига.
    val plan = controller.previewRestart(savedId)
    if (plan is RestartPlan.Blocked) {
        _error.value = plan.reason
        return@launch
    }

    ensureRuleSets(s.rules.flatMap { it.ruleSet }.distinct())
    if (settings.activeRouteId.first() == savedId && controller.state.value is VpnState.Running) {
        controller.restart("routing profile edited")
            .onFailure { _error.value = it.message ?: "не удалось перезапустить VPN" }
    }
}
```
```kotlin
// CoreController: проверка без побочных эффектов — генерация конфига с уже
// разрешёнными rule-set, без остановки ядра и без запуска.
sealed interface RestartPlan {
    data object Ok : RestartPlan
    data class Blocked(val reason: String) : RestartPlan
}

suspend fun previewRestart(routeId: Long): RestartPlan { /* generate() в try/catch */ }
```

**Совместимость.** Поведение меняется на ожидаемое; лишний рестарт только при реальном сохранении активного
профиля.

**Тест.** `app/src/test/.../RouteViewModelSaveTest.kt` (JVM с фейковым `CoreController`):
1. сохранение активного профиля при `Running` → `restart` вызван один раз с причиной;
2. сохранение неактивного → не вызван; при `Stopped` → не вызван;
3. `previewRestart` вернул `Blocked` → ядро **не** останавливалось (`stop`/`restart` не вызваны), показана
   ошибка — это R6.

**Риск.** Средний: рестарт при каждом нажатии «Сохранить» — если пользователь правит профиль многократно,
VPN перезапускается каждый раз. Приемлемо; альтернатива (сравнение содержимого) описана в карточке как
опция.

---

#### V-M06 · Xray-мост теряет `spiderX` и `alpn`
`M/L` · волна **W2** · оценка **S**

**Причина.** `XrayBridge.kt:103-116` заполняет `realitySettings`/`tlsSettings`, но не пишет `spiderX` и `alpn`;
sing-box-путь ALPN сохраняет (`Outbounds.kt:88-110`), ПК сохраняет оба (`xrayStreamSetting.cpp:62-65,317,352,362`).

**Правки.**
1. `config/.../gen/XrayBridge.kt:104-111` — добавить `spiderX`.
2. `config/.../gen/XrayBridge.kt:112-117` — добавить `alpn` (для `tls`-ветки).
3. `config/.../gen/XrayBridge.kt` — для `reality` тоже добавить `alpn` (Xray поддерживает `alpn` в
   `realitySettings`, начиная с 24.x; если версия ядра в проекте ниже — проверить по `MOBILE_RELEASE`).

**Код.**
```kotlin
if (security == "reality") {
    put("realitySettings", buildJsonObject {
        /* … show, serverName, publicKey, shortId, fingerprint … */
        spec.tls?.spiderX?.let { put("spiderX", it) }
        if (!spec.tls?.alpn.isNullOrEmpty()) put("alpn", buildJsonArray { spec.tls!!.alpn.forEach { add(it) } })
    })
} else if (security == "tls") {
    put("tlsSettings", buildJsonObject {
        /* … serverName, allowInsecure, fingerprint … */
        if (!spec.tls?.alpn.isNullOrEmpty()) put("alpn", buildJsonArray { spec.tls!!.alpn.forEach { add(it) } })
    })
}
```

**Совместимость.** Только добавляет ключи; старые конфиги (без них) работают как раньше.

**Тест.** `config/src/test/.../gen/XrayBridgeTest.kt` (новый): спека с `spiderX="/spx"`, `alpn=["h2","http/1.1"]`
→ в `xray.outbounds[0].streamSettings.realitySettings` есть `spiderX`, `alpn`.

**Риск.** Низкий: неизвестный ключ в Xray-конфиге ломает старт. Гейт: `SmokeTest` проверяет, что золотые
конфиги валидны по схеме (если схема доступна) или хотя бы парсятся; ручной запуск на реальном сервере.

---

#### V-M07 · `PhantomDatabase` версии 2 без `2.json`
`L` · волна **W0** · оценка **S**

**Причина.** `data/.../PhantomDatabase.kt:39-40` — `version = 2`, `exportSchema = true`, а в
`data/schemas/app.phantom.data.PhantomDatabase/` только `1.json`: схема версии 2 никогда не экспортировалась,
будущая миграция 2→3 будет писаться вслепую.

**Правки.**
1. `data/build.gradle.kts` — убедиться, что KSP/`room.schemaLocation` указывает на `data/schemas`
   (сейчас файл 1.json лежит там, значит параметр есть; проверить, что сборка его воспроизводит).
2. Сгенерировать `2.json` сборкой `:data:kspDebugKotlin` и **закоммитить**.
3. CI-джоб `room-schema`: после сборки `git diff --exit-code data/schemas` (или `2.json` существует и
   соответствует `version`).

**Тест.** CI-джоб + `data/src/androidTest/.../DatabaseTest.kt`: `openHelper.readableDatabase.version == 2` и
`schema 2.json` существует в APK-tests assets (или проверка файловой системы репозитория в JVM-тесте
`SchemaExportTest`).

**Риск.** Низкий.

---

#### V-M08 · Разбор DNS-сервера: `udp://`, IPv6, диапазон порта
`L` · волна **W2** · оценка **M**

**Причина.** `config/.../gen/Dns.kt:36-76`: `address.startsWith("local")` (сработает на `localhost`),
`udp://` не снимается (список схем `:42` — `tcp/tls/quic/https/h3`), голый IPv6 режется по последнему `:`
→ `server=":"`, `server_port=1`, порт не проверяется по диапазону.

**Правки.**
1. `Dns.kt:36-76` — заменить `dnsServerObject` на разбор через уже существующий `parseUrl`-подобный хелпер
   (или собственный: схема → тип, `[v6]:port` → host/port, проверка 1…65535).
2. `Dns.kt:38` — сравнение `== "local"`, а не `startsWith`.
3. `config/.../gen/Dns.kt` — ошибка разбора → понятное сообщение в `CoreSettings`-валидаторе
   (`Dns.build` не должен молча выдавать `server: ":"`).

**Код.**
```kotlin
private val schemes = listOf("udp", "tcp", "tls", "quic", "https", "h3")

private fun dnsServerObject(address: String): JsonObject {
    val raw = address.trim()
    if (raw == "local" || raw.isEmpty()) return buildJsonObject { put("type", "local") }
    var rest = raw
    var type = "udp"
    schemes.firstOrNull { rest.startsWith("$it://", ignoreCase = true) }?.let {
        type = it.lowercase(); rest = rest.substring(it.length + 3)
    }
    var host = rest; var port: Int? = null
    if (rest.startsWith("[")) {
        val end = rest.indexOf(']')
        require(end > 1) { "DNS: некорректный IPv6-адрес в $address" }
        host = rest.substring(1, end)
        val after = rest.substring(end + 1)
        if (after.isNotEmpty()) {
            require(after.startsWith(":")) { "DNS: мусор после IPv6 в $address" }
            port = after.substring(1).toIntOrNull()?.takeIf { it in 1..65535 }
                ?: error("DNS: некорректный порт в $address")
        }
    } else {
        val colon = rest.lastIndexOf(':')
        if (colon >= 0) {
            port = rest.substring(colon + 1).toIntOrNull()?.takeIf { it in 1..65535 }
                ?: error("DNS: некорректный порт в $address")
            host = rest.substring(0, colon)
        }
    }
    require(host.isNotEmpty()) { "DNS: пустой хост в $address" }
    return buildJsonObject {
        put("type", type); put("server", host); port?.let { put("server_port", it) }
        /* path для https/h3 — как сейчас */
    }
}
```

**Совместимость.** Настройка DNS, которая раньше давала нерабочий конфиг, теперь даёт ошибку с текстом —
на уровне UI настроек нужно показать её и не давать сохранить.

**Тест.** `config/src/test/.../gen/DnsTest.kt` (новый): таблица
`https://8.8.8.8/dns-query` → `{type:"https", server:"8.8.8.8", path:"/dns-query"}`;
`udp://1.1.1.1` → `{type:"udp", server:"1.1.1.1"}`; `[2001:db8::1]:5353` → server без скобок, port 5353;
`2001:db8::1` → отказ (понятная ошибка); `1.1.1.1:70000` → отказ; `localhost` → отказ (не `local`).

**Риск.** Низкий.

---

#### V-M09 · `encryption` для VLESS теряется, Xray-мост жёстко пишет `none`
`L` · волна **W2** · оценка **S**

**Причина.** В мобильных парсерах/модели слова `encryption` нет; `XrayBridge.kt:81` жёстко пишет
`"encryption":"none"` — сервер с непустым `encryption` подключиться не сможет, и даже не попадёт в Xray-путь.

**Правки.**
1. `config/.../model/ServerSpec.kt:50-68` — поле `encryption: String? = null`.
2. `config/.../parse/VlessParser.kt:14-34` — читать `encryption`, выбирать `CoreKind.XRAY` при значении ≠
   `none`/пусто (как на ПК: `utils.cpp:49-62`).
3. `config/.../gen/XrayBridge.kt:81` — писать `spec.encryption ?: "none"`.
4. `config/.../gen/Outbounds.kt:16-23` — для sing-box-ветки: `encryption` не поддерживается → если задан ≠
   `none`, добавлять предупреждение (в `ConfigGenerator`), но не ронять старт (в Xray попадёт по п. 2).

**Тест.** `LinkParserTest`: `encryption=mlkem768x25519plus` → `core == XRAY`, `encryption` сохранён;
`XrayBridgeTest`: `xray.outbounds[0].settings.vnext[0].users[0].encryption == "mlkem768x25519plus"`.

**Риск.** Низкий.

---

#### V-M10 · Подписка: нет повтора через прокси при 403/451, параметры уезжают во фрагмент
`L` · волна **W6** · оценка **S**

**Причина.** 1) `sub/.../fetch/SubscriptionFetcher.kt:47-61` повторяет через прокси только при `IOException`,
а `HTTP 403/451` сразу `Error` — ровно те коды, которыми провайдер/страна блокирует. 2)
`sub/.../identity/IdentityResolver.kt:73-78` приклеивает `?a=b` строкой — при наличии `#fragment` параметры
уходят во фрагмент и не отправляются.

**Правки.**
1. `SubscriptionFetcher.kt:46-76` — вынести «выполнить запрос» в локальную функцию и повторять через
   `viaProxy` при `IOException` **или** статусе из `{403, 429, 451, 407}`.
2. `IdentityResolver.kt:73-78` — вставлять параметры перед `#`.

**Код.**
```kotlin
fun applyUrlParams(url: String, params: List<Pair<String, String>>): String {
    if (params.isEmpty()) return url
    val hashIdx = url.indexOf('#')
    val base = if (hashIdx >= 0) url.substring(0, hashIdx) else url
    val fragment = if (hashIdx >= 0) url.substring(hashIdx) else ""
    val separator = if (base.contains('?')) "&" else "?"
    val query = params.joinToString("&") { (n, v) -> "${encode(n)}=${encode(v)}" }
    return base + separator + query + fragment
}
```
```kotlin
private val retryStatuses = setOf(403, 407, 429, 451)
private fun shouldRetry(code: Int) = code in retryStatuses
```

**Совместимость.** Повтор через прокси — дополнительная попытка; если прокси нет, поведение прежнее.

**Тест.** `IdentityResolverTest.kt`: URL с `#name` → параметры перед `#`, фрагмент сохранён.
`SubscriptionFetcherTest` (MockWebServer): прямой ответ 403, прокси-ответ 200 → `FetchResult.Ok`;
оба 403 → `Error("HTTP 403")`.

**Риск.** Низкий (лишний запрос через VPN при блокировке).

---

#### V-M11 · Диагностика разбора: битый base64 и `alterId` без диапазона
`L` · волна **W2** · оценка **S**

**Причина.** `ShadowsocksParser.kt:17-25` при битом base64 возвращает `null` без причины —
`LinkParser.parse` даёт общее «unsupported or malformed ss link»; `VmessParser.kt:46` берёт `aid` без проверки.

**Правки.**
1. `ShadowsocksParser.kt:14-32` — бросать `IllegalArgumentException("ss: userinfo не base64")` /
   `"ss: в userinfo нет ':'"` (ловится `LinkParser.parse:29-32` и попадает в `ParseResult.Failed.reason`).
2. `VmessParser.kt:46` — `alterId = field("aid")?.toIntOrNull()?.takeIf { it in 0..65535 } ?: 0`.
3. `parseBody` (`LinkParser.kt:52-70`) — счётчик «N ссылок не разобрано» уже есть; убедиться, что причина
   показывается в UI импорта (сейчас показывается текст `Failed.reason`).

**Тест.** `LinkParserTest`: `ss://` с `%%%` в userinfo → `Failed.reason` содержит `base64`;
`vmess` с `aid=99999999` → `alterId == 0`.

**Риск.** Низкий.

---

#### V-M12 · WireGuard на телефоне — документированное ограничение
`L` (не дефект) · волна **W6** · оценка **S**

**Что делаем.** Ограничение остаётся (sing-box 1.13+ перенёс WireGuard в `endpoints[]`, генератор строится
вокруг per-server outbound), но перестаёт быть неожиданностью:

1. `app/.../ui/importer/ImportViewModel.kt` — при импорте WireGuard-сервера показывать предупреждение
   «Сервер сохранён, но на телефоне не поддерживается» (сейчас узнаётся только при попытке включения).
2. `app/.../ui/servers/ServerRow.kt` — бейдж «не поддерживается на этой платформе».
3. `DOCUMENTATION/` (раздел ограничений) — явный список: WireGuard нельзя выбрать сервером VPN на Android;
   экспорт/импорт ссылки работает.

**Тест.** `ImportViewModel` тест на предупреждение; UI — скриншот-тест по существующей инфраструктуре
(`ui/theme/ThemeGalleryTest` не подходит; достаточно `ServerRowTest`).

**Риск.** Нет.

---

## Итог по части D

| ID | Волна | Оценка | Основная точка правки |
|---|---|---|---|
| V-M01 | W1 | M | `AndroidPlatform.kt:79-97`, `ConfigGenerator.kt:161-170`, `AppPickerScreen.kt:66-70` |
| V-M02 | W1 | M | `RouteViewModel.kt:156-166`, `Rules.kt:27-55`, `QuickRuleForm.kt:86-100` |
| V-M03 | W1 | L | `RuleSetManager.kt:40-53`, `CoreController.kt:136-146`, `PhantomRuntime.kt:85` |
| V-M04 | W2 | M | `LinkParser.kt:196-213`, `VlessParser.kt:12`, `pc/utils.cpp:49-62` |
| V-M05 | W1 | M | `RouteViewModel.kt:131-140` |
| V-M06 | W2 | S | `XrayBridge.kt:103-117` |
| V-M07 | W0 | S | `data/schemas/…/2.json` |
| V-M08 | W2 | M | `Dns.kt:36-76` |
| V-M09 | W2 | S | `ServerSpec.kt`, `VlessParser.kt`, `XrayBridge.kt:81` |
| V-M10 | W6 | S | `SubscriptionFetcher.kt:46-76`, `IdentityResolver.kt:73-78` |
| V-M11 | W2 | S | `ShadowsocksParser.kt:14-32`, `VmessParser.kt:46` |
| V-M12 | W6 | S | импорт/бейдж/док |
