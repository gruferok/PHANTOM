# H. Новые находки (N1…N6)

Шесть находок, которых не было ни в одной из проанализированных веток-отчётов. Они появились при чтении кода
для этого плана и **не дублируют** V-карточки: каждая описывает отдельный механизм.

| ID | Тяжесть | Волна | Оценка | Где |
|---|---|---|---|---|
| N1 | M | W1 | M | `CoreController.kt:67,72,104`, `:127-131`, `:133-157`, `RuleSetManager.kt:31-52` |
| N2 | L | W3 | S | `LanSyncProtocol.kt:240-262` |
| N3 | L | W1 | S | `ConfigGenerator.kt:19-30, 57-62, 110-120`, `XrayBridge.kt:24-45`, `CoreController.kt:77` |
| N4 | L | W1 | S | `RoutesRepo.cpp:530-539` |
| N5 | L (покрытие) | W1 | S | `config/src/test/.../ConfigGeneratorTest.kt:36-56` |
| N6 | M | W2 | S | `wireguard.cpp:22-30`, `:181-183`, `:437`, `WireGuardParser.kt:11,18-19,23-24` |

---

## N1 · `CoreController` держит общий `lock` на время скачивания rule-set
`M` · волна **W1** · оценка **M** · зависит от: V-M03 (тот же код)

**Что проверено.** `CoreController.start` (`:67`), `switchTo` (`:72`) и `restart` (`:104`) — все под
`lock.withLock`; `restartLocked` — `:127-131`, `startLocked` — `:133-157`. Внутри `startLocked` вызывается
`ruleSets(names)`, где `RuleSetManager.ensure` скачивает каждый
rule-set **последовательно** (`RuleSetManager.kt:31-52`) с `callTimeout(60 s)` на клиенте. На это время
заблокированы `stop()`, `restart()` и любой переключатель в UI: пользователь нажимает «выключить» — ничего не
происходит, иногда минуты.

**Правки.**
1. `CoreController.kt:133-157` — разделить на `prepare(serverId)` (чтение конфига + разрешение rule-set, **вне**
   `lock`) и `commit(input)` (генерация + `core.start`, под `lock`).
2. `CoreController.kt:67` — `start`: `prepare` → `lock.withLock { commit }`.
3. `CoreController.kt:104` — `restart`: то же; `stop()` остаётся коротким и не ждёт загрузок.
4. `CoreController.kt:72` (`switchTo`) — `prepare` вне замка (генерация нового сервера не трогает состояние),
   `commit` под замком.

**Код.**
```kotlin
suspend fun start(serverId: Long, autoModeId: Long? = null): Result<Unit> {
    val prepared = prepare(serverId) ?: return fail("сервер $serverId не найден")
    return lock.withLock { commit(prepared, autoModeId) }
}

private suspend fun prepare(serverId: Long): GenerateInput? {
    val base = gen(serverId) ?: return null
    val names = base.route.rules.flatMap { it.ruleSet }.distinct()
    val resolution = if (names.isEmpty()) RuleSetResolution(emptyMap(), emptyList()) else ruleSets.resolve(names)
    if (resolution.missing.isNotEmpty()) {
        throw RuleSetMissingException("Не скачаны rule-set: ${resolution.missing.joinToString()}")
    }
    return base.copy(ruleSetFiles = resolution.files, generation = 1, bridgeSecret = newSecret())
}
```

**Совместимость.** Состояние `VpnState` меняется в том же порядке; единственное отличие — кнопка «выключить»
работает во время подготовки, а `start` может быть отменён (`prepare` проверяет, что сессия не отменена,
через `Job.isActive`).

**Тест.** `CoreControllerConcurrencyTest` (JVM, подставной `RuleSetManager` с задержкой 2 с): `stop()` во
время `start()` завершается быстрее 200 мс; UI получает `Stopped`; последующий `start()` работает.

**Риск.** Средний: двухфазный старт — новое состояние (`prepared`, но ещё не запущено). Покрыт тестом и
guard-ом «`commit` проверяет, что `prepare` не устарел» (сверка `serverId`).

---

## N2 · `parseResponse` на телефоне не ограничивает тело ответа
`L` · волна **W3** · оценка **S** · зависит от: V-L01

**Причина.** `LanSyncProtocol.kt:240-262` (`parseResponse`) не сравнивает `declared` с
`LanSync.MAX_BODY_BYTES`; ограничение есть только в вызывающем (`readBytesLimited`,
`LanSyncService.kt:395-406`). Любой другой вызывающий (тест, будущий код) получает строку неограниченной
длины по заявленному `Content-Length` вплоть до `Int.MAX`.

**Правки.**
1. `LanSyncProtocol.kt:240-262` — `declared > LanSync.MAX_BODY_BYTES` → `error = "body too large"`
   (телефонная пара к V-L02, где то же делается в `ParseResponse` на ПК; имена кейсов общие).
2. То же для ветки без `Content-Length` (проверять `bytes.size` до создания строки).

**Код.**
```kotlin
val declared = headers["content-length"]?.toIntOrNull()
if (declared != null && declared > LanSync.MAX_BODY_BYTES) return LanSyncResponse(error = "body too large")
```

**Совместимость.** Корректные ответы ПК (< 16 МиБ) не меняются.

**Тест.** `LanSyncProtocolTest` (Kotlin): `responseOverCap` → `error == "body too large"`.

**Риск.** Нет.

---

## N3 · `GenerateInput.bridgeSecret` имеет рабочий дефолт `"phantom"`
`L` · волна **W1** · оценка **S** · зависит от: —

**Причина.** `ConfigGenerator.kt:28` объявляет `bridgeSecret: String = "phantom"`. Продовый путь его
перекрывает — `CoreController.kt:141` (`base.copy(… bridgeSecret = newSecret())`) и `:163`
(`current?.input?.bridgeSecret ?: newSecret()`), — но **база** приходит из `PhantomRuntime.kt:148-155` без
секрета, то есть держится на дефолте, и эта же база уходит в предпроверку `ConfigGenerator.generate(it)` на
`CoreController.kt:77`. Ещё один зашитый `"phantom"` — `ConfigGenerator.kt:116` в `probeFor`. Итог: любой
новый вызывающий (или забытый `copy`) молча получает loopback-socks с логином/паролем `phantom`; для Xray
это доступ к чужому трафику для любого процесса на устройстве.

**Правки.**
1. `ConfigGenerator.kt:28` — дефолт `""` (пустая строка как маркер «не задан»), а не рабочий пароль.
2. `ConfigGenerator.kt:57-62` — при непустом `bridgeTargets` требовать секрет:
   `require(input.bridgeSecret.isNotEmpty()) { "bridgeSecret must be set for an Xray bridge" }`.
3. `XrayBridge.build` (`XrayBridge.kt:24`) — `require(secret.isNotEmpty())` в начале: защита в глубину для
   прямых вызовов (`probeFor`, будущие).
4. `ConfigGenerator.kt:116` (`probeFor`) — `randomSecret()` вместо литерала `"phantom"`; хелпер там же
   (`SecureRandom`, 8 байт → 16 hex), модуль `config` — JVM, зависимостей не добавляет.
5. **`CoreController.kt:77`** — обязательный пункт: предпроверка генерирует базу **до** `copy` с секретом,
   поэтому после п.1 она начнёт падать `IllegalArgumentException` вместо `UnsupportedServerException` и
   сообщение для WireGuard подменится. Правка: `.also { ConfigGenerator.generate(it.copy(bridgeSecret = newSecret())) }`.
6. Все конструкторы `GenerateInput(` без секрета — 9 мест (перечислены ниже), поставить
   `bridgeSecret = "test-secret"`. `PhantomRuntime.kt:148` менять не нужно: прод-путь всегда перекрывает
   секрет, а предпроверка после п.5 тоже.

**Код.**
```kotlin
data class GenerateInput(
    // ...
    val bridgeSecret: String = "",     // "" = не задан; generate() требует значение для Xray-бриджа
)
```
```kotlin
// ConfigGenerator.generate(), до XrayBridge.build
if (bridgeTargets.isNotEmpty()) {
    require(input.bridgeSecret.isNotEmpty()) { "bridgeSecret must be set when an Xray bridge is built" }
}
```

**Совместимость.** Сохранённые конфиги и БД не затрагиваются. Продовое поведение не меняется: секрет и
сейчас выдаётся в `CoreController` на каждый старт. Меняется только то, что забыть его теперь нельзя.

**Тест.** `ConfigGeneratorTest`: `GenerateInput(server = xrayServer(), …, bridgeSecret = "")` →
`assertFailsWith<IllegalArgumentException>`; `XrayBridgeTest` (или тот же файл): `XrayBridge.build(…, "")` →
исключение. В `CoreControllerTest` — новый кейс `switchToWireGuardKeepsRunningServerIntact`: предпроверка
`switchTo` на WireGuard-сервер по-прежнему даёт `UnsupportedServerException`-сообщение, а не
`IllegalArgumentException` (регрессия на п.5).

**Перечень мест `GenerateInput(` без секрета** (проверено `grep -rn "GenerateInput(" --include=*.kt`):
`app/src/test/.../RouteViewModelTest.kt:98`, `app/src/test/.../SettingsViewModelTest.kt:124`,
`config/src/test/.../ConfigGeneratorTest.kt:15`, `config/src/test/.../RuleServerBridgeTest.kt:25`, `:40`,
`config/src/test/.../ServerDomainResolverTest.kt:24`, `config/src/test/.../UnsupportedServerTest.kt:19`, `:40`,
`service/src/test/.../CoreControllerTest.kt:69`. Прод: `service/src/main/.../PhantomRuntime.kt:148`.

**Риск.** Низкий, но правка без п.5 ломает запуск любого Xray-сервера на телефоне — это и есть главный
регрессионный риск карточки.

---

## N4 · `RoutesRepo::UpdateRouteProfiles` читает вне мьютекса
`L` · волна **W1** · оценка **S** · зависит от: V-P01

**Причина.** `RoutesRepo.cpp:530-539` выполняет `SELECT id FROM route_profiles`, и только **после** этого
(`:539`) берёт `QMutexLocker`. Ещё один путь, где к общему соединению обращаются вне сериализации: запрос
видит промежуточное состояние чужой транзакции, а `existingIds` используется для решения, какие строки
удалять.

**Правки.**
1. `RoutesRepo.cpp:530-540` — перенести чтение внутрь мьютекса (сразу после `QMutexLocker`).
2. Проверить остальные `db.query` в репозиториях на ту же ошибку (grep `db.query` и порядок с `QMutexLocker`).

**Код.**
```cpp
void RoutesRepo::UpdateRouteProfiles(const QList<std::shared_ptr<RouteProfile>>& routeProfiles) {
    QMutexLocker locker(&mutex);
    QSet<int> existingIds;
    if (auto query = db.query("SELECT id FROM route_profiles")) {
        while (query->executeStep()) existingIds.insert(query->getColumn(0).getInt());
    }
    // ...
}
```

**Совместимость.** Порядок блокировок не меняется (мьютекс репозитория → `writeMutex_` из V-P01).

**Тест.** `DatabaseConcurrencyTest` (R6): параллельные `UpdateRouteProfiles` из 4 потоков не удаляют строки,
созданные другим потоком.

**Риск.** Низкий.

---

## N5 · `ConfigGeneratorTest` не покрывает `ONLY = [ownPackage]`
`L` (тестовое покрытие) · волна **W1** · оценка **S** · зависит от: V-M01

**Что проверено.** `config/src/test/.../ConfigGeneratorTest.kt:36-56`: `onlyModeUsesIncludePackage` (`:37-41`)
и `onlyModeDoesNotAlsoWriteADenyList` (`:42-50`) берут `listOf("org.telegram.messenger")`,
`onlyModeWithNoAppsCapturesEverythingButOurselves` (`:51-56`) — **пустой** список. Случая, где allow-list
состоит ровно из своего пакета и после фильтра становится пустым, нет ни одного — при том что тест с пустым
списком уже проверяет вырожденный случай и создаёт впечатление покрытого. Именно поэтому V-M01 проходит CI.

**Правки.** Три теста в `ConfigGeneratorTest.kt`: `ONLY = [ownPackage]`, `ONLY = [ownPackage, чужой]`,
`ONLY = []` — это и есть regression-набор для V-M01 (см. карточку V-M01, «Тест»). Первый обязан падать до
правки V-M01 (иначе он ничего не доказывает) — это условие приёмки, а не пожелание.

**Совместимость.** Только тесты.

**Тест.** `:config:testDebugUnitTest`.

**Риск.** Нет.

---

## N6 · Ссылка WireGuard в «чужом» диалекте молча теряет `reserved` и локальный адрес
`M` · волна **W2** · оценка **S** · зависит от: —

**Что проверено (чтение кода; Qt в среде проверки нет — запустить `ParseFromLink` было нечем).**
Разбор ссылки WireGuard у ПК и у телефона расходится в трёх местах, и каждое расхождение теряет данные молча,
не сообщая об ошибке:

1. `pc/src/configs/outbounds/wireguard.cpp:22-30` — `reserved` режется **только по `-`** (`:25`), а значения `≤ 0`
   отбрасываются (`:27`). Телефон тот же параметр режет **только по `,`** (`WireGuardParser.kt:23-24`). Значит
   `reserved`, записанный одной стороной, вторая сторона теряет целиком (`"1-2-3".split(",")` → не число →
   `mapNotNull{ toIntOrNull() }` → пусто; `"1,2,3"` для ПК → `QString::toInt` = 0 → отброшено по `:27`).
2. `wireguard.cpp:181-183` — локальные адреса читаются **только** из `local_address`; параметр `address=`
   (его понимает телефон, `WireGuardParser.kt:18-19`) ПК игнорирует. Итог: `address` пуст → генератор
   (`wireguard.cpp:437` — цикл по `address`) не пишет в конфиг ни одного локального адреса, интерфейс
   поднимается без IP.
3. Экспорт ПК (`:63` `reserved` через `-`, `:247` `local_address` через `-`) симметричен пункту 1 и 2, то есть
   «родной» формат ПК телефон не разбирает по схеме и параметру адресов (это уже V-B02, п.1) и по `reserved`
   (эта карточка).

**Правки.**
1. `wireguard.cpp:25` — резать `reserved` и по `,`, и по `-`; `:27` — принимать значение `0` (резервный байт
   со значением 0 легитимен, сейчас он выкидывается вместе с ошибкой разбора).
2. `wireguard.cpp:181-183` — если `local_address` пуст, брать `address` (и резать его тоже по `,` и по `-`).
3. Канон экспорта не меняется (`local_address` + `-`): приём становится терпимым, запись — как была.

**Совместимость.** Старые ссылки читаются как раньше; ссылки сторонних клиентов перестают терять параметры.
Формат на диске (`ReadJson`/`WriteJson`) не затрагивается — правка только в `ParseFromLink`.

**Тест.** В корпус `testdata/links/wireguard.txt` (D1) четыре строки: `wg://h:1?…&local_address=A/32-B/128`,
`wireguard://h:1?…&address=A/32,B/128`, `…&reserved=1,2,3`, `…&reserved=0-1-2`; ожидание — `reserved == {0,1,2}`
и непустой `address` на всех четырёх (R15). Строки с `reserved=1,2,3` и `reserved=0-1-2` до правки дают пустой
список — тест обязан падать до неё.

**Риск.** Низкий: меняется только разбор строки.

**Что этой карточкой не проверено.** Влияние потерянного `reserved` на само соединение (нужны ли эти байты
Cloudflare-WARP, чтобы отвечать) из среды проверки установить нельзя: UDP-выход закрыт, endpoint не отвечает
на настоящий handshake (измерено, см. `REVIEW.md` §9.7). Поэтому здесь фиксируется только измеримое —
параметр теряется молча, — а не «из-за этого не подключается».
