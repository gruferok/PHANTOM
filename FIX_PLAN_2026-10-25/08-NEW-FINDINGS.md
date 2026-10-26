# H. Новые находки (N1…N8)

Восемь находок, которых не было ни в одной из проанализированных веток-отчётов. Они появились при чтении кода
для этого плана и **не дублируют** V-карточки: каждая описывает отдельный механизм.

| ID | Тяжесть | Волна | Оценка | Где |
|---|---|---|---|---|
| N1 | M | W1 | M | `CoreController.kt:67,72,104`, `:127-131`, `:133-157`, `RuleSetManager.kt:31-52` |
| N2 | L | W3 | S | `LanSyncProtocol.kt:240-262` |
| N3 | L | W1 | S | `ConfigGenerator.kt:19-30, 57-62, 110-120`, `XrayBridge.kt:24-45`, `CoreController.kt:77` |
| N4 | L | W1 | S | `RoutesRepo.cpp:530-539` |
| N5 | L (покрытие) | W1 | S | `config/src/test/.../ConfigGeneratorTest.kt:36-56` |
| N6 | M | W2 | S | `wireguard.cpp:22-30`, `:181-183`, `:437`, `WireGuardParser.kt:11,18-19,23-24` |
| N7 | M | W2 | M | `wireguard.cpp` (35 мест), `TLS.cpp` (29), `xrayStreamSetting.cpp` (29), `transport.cpp` (8), `DialFields.cpp` (8) |
| N8 | M | W0 | S | `DOCUMENTATION/BUILD_INSTRUCTIONS.md:14,19`, `core/server/go.mod:3` |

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

## N6 · Ссылка WireGuard в «чужом» диалекте молча теряет `reserved`, адрес и порт
`M` · волна **W2** · оценка **S** · зависит от: —

**Как проверено (это уже не чтение кода).** Qt в среде проверки нашёлся: `PySide6` 6.12 с QtCore 6.12 из PyPI —
та же библиотека, с которой линкуется ПК (скомпилировать сам `wireguard.cpp` нельзя, dev-заголовков Qt нет).
Поэтому `QUrl::host/port`, `QUrlQuery::hasQueryItem/queryItemValue`, `QString::split/toInt` прогнаны на реальных
ссылках, а результат прогнан через порт `Peer::ParseFromLink` (:11-34) и `wireguard::ParseFromLink` (:167-199).
Измерено (Qt 6.12, `wireguard.cpp:22-30`, `:181-183`, `Outbound.cpp:85-87`):

| Ссылка | `Peer::port` | `reserved` после разбора | `address` после разбора |
|---|---|---|---|
| `wg://h:968?…&reserved=1,2,3` (через запятую) | 968 | `[]` — `toInt("1,2,3") = 0`, отброшено по `:27` | — |
| `wg://h:968?…&reserved=0-1-2` (нулевой байт) | 968 | `[1, 2]` — `0` выброшен | — |
| `wg://h:968?…&reserved=1-2-3` | 968 | `[1, 2, 3]` | — |
| `wireguard://h:968?…&address=A,B` | 968 | `[]` (нет `reserved`) | `[]` — параметр `address` не читается |
| `wg://h?…` (порта нет) | **-1** | — | `[172.16.0.2/32]` |

То есть: `reserved` в записи через запятую теряется целиком, нулевой байт теряется всегда (а он легитимен),
диалект `address=` игнорируется, и порт по умолчанию не подставляется (телефон подставляет 51820,
`WireGuardParser.kt:31`). Ни одна из этих потерь не сопровождается ошибкой: профиль создаётся «успешно».
Дополнительно: экспорт ПК (`:63` `reserved` через `-`, `:247` `local_address` через `-`, `:240` схема `wg`)
симметричен только сам себе — телефон такой формат не разбирает вовсе (V-B02, п.1).

**Правки.**
1. `wireguard.cpp:25` — резать `reserved` и по `,`, и по `-`; `:27` — принимать значение `0` (байт 0 легитимен).
2. `wireguard.cpp:181-183` — если `local_address` пуст, брать `address` (резать по `,` и по `-`).
3. Порт по умолчанию: если `url.port() <= 0` — 51820 (как у телефона), а не `-1`.
4. Канон экспорта не меняется (`local_address` + `-`): приём становится терпимым, запись — как была.

**Совместимость.** Старые ссылки читаются как раньше; ссылки сторонних клиентов перестают терять параметры.
Формат на диске (`ReadJson`/`WriteJson`) не затрагивается — правка только в `ParseFromLink`.

**Тест.** В корпус `testdata/links/wireguard.txt` (D1) пять строк — ровно строки таблицы выше; ожидание:
`reserved == [1,2,3]` для записей через запятую и через дефис, `reserved == [0,1,2]` для нулевого байта,
непустой `address` для `address=`-диалекта, `port == 51820` при отсутствии порта. Все пять до правки дают
не то, что ожидается (проверено прогоном выше) — то есть тест обязан падать до неё.

**Риск.** Низкий: меняется только разбор строки.

**Что этой карточкой не проверено.** Влияние потерянного `reserved` на само соединение (нужны ли эти байты
Cloudflare-WARP, чтобы отвечать) из среды не установить: UDP-выход закрыт, endpoint не отвечает на настоящий
handshake (измерено, `REVIEW.md` §9.7). Здесь фиксируется только измеримое — параметр теряется молча.

---

## N7 · ПК читает query в `PrettyDecoded`: `%2B`, `%2F`, `%25`, `%3A`, `%40` остаются закодированными
`M` · волна **W2** · оценка **M** · зависит от: N6

**Что измерено (Qt 6.12 через `PySide6`, тот же QtCore, что у ПК).** `QUrlQuery::queryItemValue(key)` без
второго аргумента возвращает **`PrettyDecoded`**, а этот режим декодирует не всё: разделители URI он оставляет
закодированными. Прогон (`wg://h:1?k=<значение>`, вывод — то, что вернул Qt):

| на входе | `queryItemValue(k)` (как в коде) | `queryItemValue(k, FullyDecoded)` |
|---|---|---|
| `aB3%2BdE6%2FgH9%2BjK2%3DlM5%2BnO8%2FpQ1%3DsR4%3D` | `aB3%2BdE6%2FgH9%2BjK2=lM5%2BnO8%2FpQ1=sR4=` (42 симв., мусор) | `aB3+dE6/gH9+jK2=lM5+nO8/pQ1=sR4=` (32) |
| `p%40ss%2Bword` | `p%40ss%2Bword` | `p@ss+word` |
| `100%25real` | `100%25real` | `100%real` |
| `a%3Ab%40c` | `a%3Ab%40c` | `a:b@c` |
| `two%20words`, `%D0%BF…` | декодируются | декодируются |

Масштаб: в `pc/src` **200** вызовов `queryItemValue`, из них `FullyDecoded` передают **32**, то есть **168**
читают в `PrettyDecoded` — в том числе `wireguard.cpp` (35), `TLS.cpp` (29), `xrayStreamSetting.cpp` (29),
`transport.cpp` (8), `DialFields.cpp` (8), `hysteria.cpp` (7), `tailscale.cpp` (7), `tuic.cpp` (5),
`vmess.cpp` (4), `shadowsocks.cpp` (3). Практический эффект: любая ссылка, где значения percent-encoded
(так их пишут панели подписок, `Uri.encode` на Android, `urlencode` в скриптах), приходит с `%2B`/`%2F`/`%40`/
`%25` внутри: base64-ключи WireGuard/`vmess` превращаются в 42-символьный мусор, пароли с `+`, `/`, `%`, `@`,
`:` — в другой пароль. Ссылка при этом импортируется «успешно», а соединение не устанавливается.
Собственный экспорт ПК (`QUrl::toString()`) `+` не кодирует, поэтому «ПК → ПК» работает и дефект не виден;
ломается ровно на межклиентских ссылках.

**Правки.**
1. Все 168 мест — второй аргумент `QUrl::FullyDecoded` (`queryItemValue("k", QUrl::FullyDecoded)`), как уже
   сделано в `TLS.cpp:208`, `transport.cpp:24-38`, `xrayStreamSetting.cpp:247-249`.
2. Проверить пары «запись/чтение» внутри репозитория: `Outbound.cpp:90` уже читает фрагмент как `FullyDecoded`,
   значит и `ExportToLink` должен писать через `QUrl::FullyEncoded`, чтобы round-trip не зависел от того, какие
   символы Qt решит оставить «pretty».
3. Отдельно — `wireguard.cpp`: `ParseFromLink` не должен полагаться на то, что экспортёр оставил `+` литеральным.

**Совместимость.** Меняется только декодирование при импорте: ссылки, которые сейчас читаются правильно,
продолжают читаться (для них `%XX` просто нет); ссылки, которые сейчас читаются неправильно, начинают
читаться правильно. Профили на диске не затрагиваются.

**Тест.** В корпус `testdata/links/` — по строке на каждый протокол с percent-encoded секретом
(`private_key`, `password`, `uuid`) и ожиданием «секрет побайтово равен исходному»; плюс round-trip
`ExportToLink → ParseFromLink` для всех протоколов (он же ловит пункт 2).

**Риск.** Средний: 168 механических правок в разборе ссылок; закрывается корпусом D1 и round-trip-тестом, а не
чтением диффа.

---

## N8 · Документированная команда сборки ядра не работает, а тулчейн не закреплён
`M` · волна **W0** · оценка **S** · зависит от: V-D01

**Как проверено.** Ядро собрано по-настоящему: зависимости взяты из github-зеркал
(`tools/verify/go/github_only_build.sh`, 31 модуль + заглушки для windows-only), `gen/` сгенерирован из
`libcore.proto`, сборка идёт с `GOPROXY=off` — сеть уже не участвует. Дальше — три измерения:

| Что | Результат |
|---|---|
| `go build -tags "…,with_ech,…"` (команда из `BUILD_INSTRUCTIONS.md:19`) | **не компилируется**: `third_party/sing-box/common/tls`: «the separate `with_ech` build tag has been deprecated…» — тег в этой версии вендоренного sing-box превращён в принудительный `#error` |
| то же без `with_ech`, Go **1.27.3** | компилируется, **линковка падает**: `relocation target golang.org/x/net/http2.(*Transport).connPool not defined` (`transport/v2rayhttp/force_close.go:46`, `sing-trusttunnel`) |
| то же без `with_ech`, Go **1.26.6** (ровно то, что в `go.mod:3`) | **собирается**: `phantomcore`, 89,9 МБ; запуск печатает `sing-box: unknown / Xray-core: 26.7.28`, дальше `parent check` (запуск не из GUI) — то есть бинарь живой |
| `go test ./...` на Go 1.26.6 | `ok ThroneCore`, `ok internal/{browsercdp,slot,xray}`, `ok mobile/phantomcore`; единственный FAIL — `internal/boxdns/winipcfg` (windows-only пакет, `build constraints exclude all Go files` на linux — ожидаемо) |

То есть сборка ядра **не заблокирована**, но: команда в документации содержит тег, который ломает
компиляцию, а версия тулчейна не закреплена ни в `go.mod` (`toolchain` отсутствует), ни в документации
(«Go 1.22+», `:14` и `:49`). На Go 1.27 сборка падает на `//go:linkname`-символе, который компилятор
1.27 больше не эмитит, — то есть «Go 1.22+» неверно дважды: и снизу (нужен ≥1.26 ради возможностей
языка), и сверху (1.27 ломает линковку).

**Правки.**
1. `DOCUMENTATION/BUILD_INSTRUCTIONS.md:19` — убрать `with_ech` из `-tags`; `:14` и `:49` — «Go 1.26.x»
   вместо «Go 1.22+», с указанием, почему 1.27 не годится (ссылка на `force_close.go`).
2. `SOURCE_CODE/core/server/go.mod` — добавить `toolchain go1.26.6` (жёсткий пин; на 1.27 линковка
   падает — проверено).
3. CI-джоб `ci:clean-build` (W0) собирает **с `-tags` из документации**, без `with_ech`, на пине из
   `go.mod`; расхождение документа и `go.mod` — красный билд, а не сюрприз у пользователя.

**Совместимость.** Код не меняется — только документация, `go.mod` и CI. Пин тулчейна не влияет на
мобильную сборку (`gomobile` тянет свой).

**Тест.** `tools/verify/go/github_only_build.sh --test` (в репозитории): клонирует зеркала, генерирует
`gen/`, собирает с `-tags` из документации и прогоняет `go test ./...`, требуя `ok ThroneCore` и отсутствия
FAIL, кроме windows-only пакетов. В `run_all.py` — маркеры: `BUILD_INSTRUCTIONS.md` не должен содержать
`with_ech`, `go.mod` должен содержать `toolchain`.

**Риск.** Низкий: правка документации и пина. Единственный риск — забыть обновить пин при переходе на
новый Go, и это ловится теми же маркерами.
