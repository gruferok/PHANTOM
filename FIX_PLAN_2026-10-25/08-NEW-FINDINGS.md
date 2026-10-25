# H. Новые находки верификации N1–N5

Эти дефекты не были в ветках-отчётах; они найдены при проверке (`../REVIEW_VERIFICATION_2026-10-25/04-COVERAGE-AND-LIMITS.md`).
N1 и N4 входят в волну W1 (прямо влияют на «VPN не включается/не выключается»), N2 — в W3, N3 — в W1 как часть
решения I7, N5 — тестовое покрытие для V-M01.

---

#### N1 · `startLocked` держит общий `Mutex` на время скачивания rule-set
`M` · волна **W1** · оценка **M** · зависит от: V-M03 (тот же код)

**Причина.** `CoreController.start` берёт `lock.withLock` (`CoreController.kt:67-71`), внутри `startLocked`
(`:131-152`) вызывается `ruleSets(names)`, а `RuleSetManager.ensure` (`:46-53`) скачивает **каждый** rule-set
последовательно (до 60 с на файл, `callTimeout`). На это время заблокированы `stop()`, `swap` и любой
перезапуск: пользователь нажимает «выключить» — ничего не происходит.

**Правки.**
1. `CoreController.kt:64-75` — двухфазный `start`: подготовка (чтение сервера + rule-set) вне замка, запуск —
   под замком.
2. `CoreController.kt:131-152` — `startLocked` принимает уже готовые `GenerateInput`-компоненты.
3. `CoreController.kt:100-110` (`restart`) — та же схема: подготовка вне замка.
4. `CoreController.kt:153-180` (`swapProbe`) — не трогает rule-set, остаётся под замком.

**Код.**
```kotlin
suspend fun start(serverId: Long, autoModeId: Long? = null): Result<Unit> {
    // Всё, что может длиться (сеть, диск), делается до замка: под ним остаются
    // только генерация конфига и запуск ядра — иначе stop() ждёт загрузки файлов.
    val base = gen(serverId) ?: return fail("сервер $serverId не найден")
    val names = base.route.rules.flatMap { it.ruleSet }.distinct()
    val resolution = if (names.isEmpty()) RuleSetResolution(emptyMap(), emptyList()) else ruleSets(names)
    if (resolution.missing.isNotEmpty()) {
        return fail("Не скачаны rule-set: ${resolution.missing.joinToString(", ")}")
    }

    return lock.withLock {
        // Маршрут мог измениться, пока шла загрузка: сверяем наборы и переиспользуем
        // скачанное, но только если он тот же.
        val fresh = gen(serverId) ?: return@withLock fail("сервер $serverId не найден")
        val freshNames = fresh.route.rules.flatMap { it.ruleSet }.distinct().toSet()
        if (freshNames != resolution.files.keys + resolution.missing) {
            return@withLock fail("Маршрут изменился во время загрузки, повторите включение")
        }
        startLocked(fresh, resolution)
    }
}
```

**Совместимость.** Поведение кнопок не меняется, меняется только задержка реакции.

**Тест.** `service/src/test/.../CoreControllerLockTest.kt` (JVM, `runTest` с виртуальным временем):
1. `ruleSets` зависает на 5 с → `stop()` завершается быстрее 100 мс и ядро остановлено;
2. второй `start` во время загрузки первого не встаёт в очередь навсегда (завершается ошибкой/успехом в
   пределах таймаута);
3. маршрут изменился между фазами → `VpnState.Failed` с текстом, ядро не запущено.

**Риск.** Средний: двойное чтение `gen(serverId)` и сверка наборов rule-set — источник тонкой ошибки
(например, `toSet()` порядка). Митигация: сверка только множеств имён, файлы берутся из `resolution`.

---

#### N2 · `parseResponse` на телефоне не ограничивает тело
`M` · волна **W3** · оценка **S**

**Причина.** `LanSyncProtocol.kt:240-262` (`parseResponse`) не проверяет `declared` против
`LanSync.MAX_BODY_BYTES`; ограничение есть только у вызывающего (`readBytesLimited`,
`LanSyncService.kt:402`). Любой другой вызывающий (тесты, будущий код) получает неограниченную строку.

**Правки.**
1. `LanSyncProtocol.kt:251-259` — проверка `declared > LanSync.MAX_BODY_BYTES` → `error = "body too large"`.
2. `LanSyncProtocol.kt` — то же для ветки «нет `Content-Length`» (`bytes.size - bodyStart` может быть больше
   предела: проверять до создания строки).

**Код.**
```kotlin
val declared = length.toIntOrNull() ?: return LanSyncResponse(error = "malformed content length")
if (declared < 0) return LanSyncResponse(error = "malformed content length")
if (declared > LanSync.MAX_BODY_BYTES) return LanSyncResponse(error = "body too large")
```
```kotlin
// ветка без Content-Length
val available = bytes.size - bodyStart
if (available > LanSync.MAX_BODY_BYTES) return LanSyncResponse(error = "body too large")
```

**Совместимость.** Валидные ответы (≤ 16 МиБ) не затронуты.

**Тест.** `LanSyncProtocolTest.kt`: `Content-Length: 17000000` → `ok == false`, `error == "body too large"`;
ответ без `Content-Length` размером 17 МиБ → тот же результат; 16 МиБ ровно — `ok == true`.

**Риск.** Низкий.

---

#### N3 · `GenerateInput.bridgeSecret` по умолчанию `"phantom"`
`M` · волна **W1** · оценка **S**

**Причина.** `ConfigGenerator.kt:28` — `val bridgeSecret: String = "phantom"`. В продакшн-пути
`CoreController` всегда передаёт случайные 16 hex (`newSecret()`), но любой другой вызов (тесты, будущий код,
`probeFor` в `ConfigGenerator.kt:116` — `"phantom"` литералом) получает предсказуемый пароль socks-инбаунда,
слушающего `127.0.0.1`. Это локальная поверхность, но пароль по умолчанию в коде — прямое нарушение I7.

**Правки.**
1. `ConfigGenerator.kt:19-29` — убрать значение по умолчанию: `val bridgeSecret: String`, добавить
   `init { require(bridgeSecret.isNotBlank() && bridgeSecret.length >= 16) { … } }`.
2. `ConfigGenerator.kt:116` (`probeFor`) — генерировать секрет через `SecureRandom` (или принимать параметром).
3. Все конструкторы `GenerateInput` в тестах — передавать явный `"test-secret-0123456789"`.

**Код.**
```kotlin
data class GenerateInput(
    …
    val bridgePort: Int = 10808 + generation,
    /** Обязателен: пароль socks-инбаунда Xray-моста. Значения по умолчанию нет намеренно. */
    val bridgeSecret: String,
) {
    init {
        require(bridgeSecret.length >= 16) { "bridgeSecret must be at least 16 chars" }
    }
}
```

**Совместимость.** Только compile-time: забыть секрет теперь нельзя. Тесты правятся механически (грепом
`GenerateInput(`).

**Тест.** `ConfigGeneratorTest`: `assertFailsWith<IllegalArgumentException> { GenerateInput(..., bridgeSecret = "") }`;
тест `ProbeSecretTest`: два вызова `probeFor` дают разные секреты (мост не переиспользует пароль).

**Риск.** Низкий.

---

#### N4 · `RoutesRepo::UpdateRouteProfiles` читает вне мьютекса
`L` · волна **W1** · оценка **S** · зависит от: V-P01

**Причина.** `RoutesRepo.cpp:530-540`: `existingIds` читается запросом **до** `QMutexLocker locker(&mutex)`
(`:539`), поэтому набор «существующих» может быть снят во время чужой записи; далее `saveToDatabase` и удаление
работают уже под мьютексом, то есть решение принимается по устаревшим данным (потеря или лишнее удаление
маршрутов).

**Правки.**
1. `RoutesRepo.cpp:530-540` — перенести чтение под тот же `QMutexLocker`, который защищает запись; всю
   последовательность обернуть в `Database::Transaction` (D3), чтобы «прочитать → решить → записать → удалить»
   было одной единицей.

**Код.**
```cpp
void RoutesRepo::UpdateRouteProfiles(const QList<std::shared_ptr<RouteProfile>>& routeProfiles) {
    QMutexLocker locker(&mutex);
    Database::Transaction tx(db);
    QSet<int> existingIds;
    if (auto query = db.query("SELECT id FROM route_profiles")) {
        while (query->executeStep()) existingIds.insert(query->getColumn(0).getInt());
    }
    /* … как сейчас, но без собственных BEGIN в saveToDatabase … */
    tx.Commit();
}
```

**Совместимость.** Нет изменений в формате данных.

**Тест.** Расширение `DatabaseConcurrencyTest`: два потока одновременно вызывают `UpdateRouteProfiles` с
пересекающимися наборами → итоговый набор равен результату одного из вызовов (не смеси), без исключений.

**Риск.** Низкий; следить за отсутствием вложенных `BEGIN` (V-P01 это и обеспечивает).

---

#### N5 · `ConfigGeneratorTest` не покрывает `ONLY = [ownPackage]`
`L` (тестовое покрытие) · волна **W1** · оценка **S** · часть V-M01

**Причина.** `config/src/test/.../gen/ConfigGeneratorTest.kt:33-64` проверяет `ALL`, `EXCEPT`, `ONLY` с чужим
пакетом — и ни одного кейса, где allow-list после фильтра пустеет. Именно поэтому V-M01 проходит CI.

**Правки.**
1. `ConfigGeneratorTest.kt` — три новых теста: `ONLY = [ownPackage]`, `ONLY = [ownPackage, чужой]`,
   `ONLY = []`.
2. `service/src/androidTest/.../VpnServiceTest.kt` — кейс на фактический `VpnService.Builder`
   (см. V-M01).
3. Правило на будущее: в `README` тестового модуля (или `AGENTS.md`) — «каждый режим `AppsMode` тестируется с
   пустым, частичным и полным списком».

**Код.**
```kotlin
@Test fun onlyModeFiltersOutOwnPackage() {
    val c = gen("vless-reality-vision.txt", route = RouteSpec(
        appsMode = AppsMode.ONLY, apps = listOf(OWN_PACKAGE, "org.telegram.messenger")))
    val tun = obj(c.singbox)["inbounds"]!!.jsonArray[0].jsonObject
    assertEquals(listOf("org.telegram.messenger"),
        tun["include_package"]!!.jsonArray.map { it.jsonPrimitive.content })
}

@Test fun onlyModeWithEmptyListCapturesNothing() {
    val c = gen("vless-reality-vision.txt", route = RouteSpec(appsMode = AppsMode.ONLY, apps = emptyList()))
    val tun = obj(c.singbox)["inbounds"]!!.jsonArray[0].jsonObject
    assertNull(tun["include_package"])
    assertEquals(listOf(OWN_PACKAGE), tun["exclude_package"]!!.jsonArray.map { it.jsonPrimitive.content })
}
```

**Тест.** Это и есть тест (`:config:testDebugUnitTest`).

**Риск.** Нет.

---

## Итог по части H

| ID | Волна | Оценка | Основная точка правки |
|---|---|---|---|
| N1 | W1 | M | `CoreController.kt:64-75, 131-152` |
| N2 | W3 | S | `LanSyncProtocol.kt:240-262` |
| N3 | W1 | S | `ConfigGenerator.kt:19-29, 116` |
| N4 | W1 | S | `RoutesRepo.cpp:530-540` |
| N5 | W1 | S | `ConfigGeneratorTest.kt:33-64` |
