# B. LAN-синхронизация (V-L01…V-L11)

Две реализации одного протокола: ПК — `SOURCE_CODE/pc/src/sync/LanSyncProtocol.cpp` +
`SOURCE_CODE/pc/src/sync/LanSyncService.cpp`; телефон — `SOURCE_CODE/mobile/sub/src/main/kotlin/app/phantom/sub/sync/LanSyncProtocol.kt`
+ `LanSyncService.kt`. Спецификация — `DOCUMENTATION/LAN_SYNC.md`.

**Порядок внутри волны W3:** V-L01 и V-L02 (разбор) → V-L09, V-L10 (коды ответов и авторизация) →
V-L11 (производительность) → V-L08, V-L07 (обнаружение и таймауты, вместе с доком).

**В волне W1** — V-L03, V-L04, V-L05, V-L06: это не «гигиена протокола», а потеря данных и подмена
маршрутизации (V-L03 — отправитель считает отказ успехом; V-L05 зависит от типа результата из V-L03, поэтому
обе карточки обязаны быть в одной волне).

**Общая инфраструктура:** `pc/tests/LanSyncProtocolTest.cpp` и
`mobile/sub/src/test/kotlin/app/phantom/sub/sync/LanSyncProtocolTest.kt` уже есть и держат одинаковые кейсы.
Все новые кейсы добавляются в **оба** файла с одинаковыми именами — это и есть механизм I2.

---

#### V-L01 · Телефон: отрицательный `Content-Length` → `StringIndexOutOfBoundsException`
`M/H` · волна **W3** · оценка **S**

**Причина.** `parseResponse` (`LanSyncProtocol.kt:251-259`) приводит `Content-Length` к `Int` без проверки знака;
`String(bytes, bodyStart, -1)` бросает `StringIndexOutOfBoundsException`, а `serve()`/`request()` ловят только
`IOException` — исключение уходит в `viewModelScope` и роняет корутину (в худшем случае приложение).

**Правки.**
1. `LanSyncProtocol.kt:251-259` — проверка знака и предела.
2. `LanSyncService.kt:295-344` (`serve`) — ловить `Exception` (после `IOException`) и отвечать `400`, логируя.
3. `LanSyncService.kt:390-410` (`request`) — то же на клиентской стороне.

**Код.**
```kotlin
val declared = length.toIntOrNull() ?: return LanSyncResponse(error = "malformed content length")
if (declared < 0) return LanSyncResponse(error = "malformed content length")
if (declared > LanSync.MAX_BODY_BYTES) return LanSyncResponse(error = "body too large")
if (bytes.size - bodyStart < declared) return LanSyncResponse(error = "truncated body")
String(bytes, bodyStart, declared, Charsets.UTF_8)
```
```kotlin
} catch (e: IOException) {
    say("Соединение прервалось: ${e.message}")
} catch (e: Exception) {
    // Разбор чужого ответа не должен ронять корутину сервиса.
    say("Ошибка обработки соединения: ${e.message}")
}
```

**Совместимость.** Негативные/битые ответы теперь отвергаются вместо исключения. Валидные ответы не затронуты.

**Тест.** `LanSyncProtocolTest`: `parseResponse("HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n")` → `ok == false`,
`error == "malformed content length"`, и **не** бросает. Плюс тест `serve` на `Content-Length: -5` → ответ `400`.

**Риск.** Низкий.

---

#### V-L02 · ПК: `-2` (нечисло/превышение) трактуется как `npos`, ответ `ok = true`
`M` · волна **W3** · оценка **S**

**Причина.** `ParseResponse` (`LanSyncProtocol.cpp:170-199`) для любого отрицательного `length` берёт остаток
буфера и ставит `ok = true`; `ParseRequest` (`:118-126`) при `-2` отвечает ошибкой. Итог: битый ответ ПК
считает успешным, а битый запрос — нет.

**Правки.**
1. `LanSyncProtocol.cpp:170-199` — `-2` → `error = "malformed content length"`; предел `kMaxBodyBytes`.
2. `LanSyncProtocol.h:60-70` — в `Request` добавить `bool tooLarge = false;` (используется в V-L10).

**Код.**
```cpp
const long long length = contentLength(headers);
if (length == -2) {
    response.error = "malformed content length";
    return response;
}
const auto available = raw.size() - (headerEnd + 4);
if (length >= 0 && static_cast<std::size_t>(length) > available) {
    response.error = "truncated body";
    return response;
}
```

**Совместимость.** Ужесточение только для невалидных ответов; телефон такие ответы не отправляет
(`buildResponse` всегда пишет `Content-Length`).

**Тест.** `LanSyncProtocolTest.cpp`: `ParseResponse("HTTP/1.1 200 OK\r\nContent-Length: 12x\r\n\r\nbody")` →
`!ok`, `error == "malformed content length"`; зеркальный кейс в Kotlin-тесте для симметрии.

**Риск.** Низкий, но проверить, что ветка «ответ без `Content-Length`» (обрыв соединения) остаётся рабочей —
на ней построено чтение до EOF в `LanSyncService::onDisconnected`.

---

#### V-L03 · Телефон: результат применения пакета игнорируется, ответ всегда `200 {"ok":true}`
`M` · волна **W1** · оценка **M**

**Причина.** `LanSyncService.kt:330-336` получает от `bundleReceiver` строку «Пакет не применён: …» и всё равно
отвечает `200 {"ok":true}`. Отправитель (ПК или телефон) считает синхронизацию успешной, хотя база не изменилась.

**Правки.**
1. `LanSyncService.kt:44-52` — тип приёмника (сигнатура конструктора): `suspend (String) -> BundleApplyResult`.
2. `LanSyncService.kt:330-336` — по результату вернуть `200`/`400` (и `500` при исключении).
3. `LanSyncService.kt:361-380` (`runTransfer`, ветка pull) — то же: не печатать «Принято», если приём отклонён.
4. `SyncViewModel.kt:111-135` — `receiveBundle` возвращает `BundleApplyResult`, текст — в `summary`.
5. ПК (`LanSyncService.cpp:496-513`) уже отвечает `400/500` — менять не нужно, но добавить кейс в тест.

**Код.**
```kotlin
/** Итог применения входящего пакета: `ok == false` — отправителю уходит 400 с [summary]. */
data class BundleApplyResult(val ok: Boolean, val summary: String)
```
```kotlin
request.method == "POST" && request.path == "/v1/bundle" -> {
    val result = bundleReceiver(request.body)
    say(result.summary)
    if (result.ok) LanSyncProtocol.buildResponse(200, """{"ok":true}""")
    else LanSyncProtocol.buildResponse(400, error(result.summary))
}
```

**Совместимость.** Со старым ПК (он верит статусу) поведение становится корректным; старый телефон-получатель
по-прежнему отвечает `200` — новый отправитель просто не узнает об отказе (обратная деградация, не поломка).
Версия протокола остаётся 1.

**Тест.** `LanSyncServiceTest` (новый, `sub/src/test`): фейковый приёмник, возвращающий `ok=false` → ответ
содержит `HTTP/1.1 400` и текст причины. `LanSyncProtocolTest`: парсинг такого ответа клиентом → `status == 400`.

**Риск.** Средний: меняется контракт конструктора `LanSyncService` — правятся все вызывающие (один:
`SyncViewModel.kt:52-58`).

---

#### V-L04 · ПК: пакет с `active:true` переключает маршрут без согласия
`M/H` · волна **W1** · оценка **S** · зависит от: ничего

**Причина.** `BundleImporter.cpp:472-490` переключает `current_route_id`, если он ещё не равен присланному —
то есть всегда, когда профили разные. Комментарий выше обещает обратное.

**Правки.**
1. `SOURCE_CODE/pc/include/database/SettingsRepo.h:225-245` — новое поле `bool route_chosen_by_user = false;`.
2. `SOURCE_CODE/pc/src/database/SettingsRepo.cpp:110-125` — сериализация поля (таблица `keyPtr`).
3. `SOURCE_CODE/pc/src/ui/mainWindow/mainwindow_events.cpp:155-165` — при ручном выборе маршрута ставить
   `route_chosen_by_user = true`.
4. `SOURCE_CODE/pc/src/configs/import/BundleImporter.cpp:480-492` — применять `active` только если флаг `false`;
   иначе добавить в `report.warnings` строку «маршрут не переключён: на этом устройстве выбран вручную».

**Код.**
```cpp
if (source.value("active").toBool() && !dataManager->settingsRepo->route_chosen_by_user) {
    /* … как сейчас … */
} else if (source.value("active").toBool()) {
    report.warnings << QObject::tr(
        "Маршрут «%1» не активирован: на этом устройстве профиль уже выбран вручную.").arg(name);
}
```

**Совместимость.** У существующих пользователей флаг `false` (значение по умолчанию) → первое применение
пакета с `active` сработает как раньше; после первого ручного переключения — нет. Это и есть требуемая
семантика «never silently re-routes».

**Тест.** `pc/tests/BundleImportActiveTest.cpp` (новый): (а) флаг `false` → `current_route_id` меняется;
(б) флаг `true` → не меняется и есть предупреждение. Требуется вынести решение в чистую функцию
`ShouldApplyActive(bool bundleActive, bool chosenByUser)` в `src/testing/`, чтобы тест не поднимал БД.

**Риск.** Низкий; UI-флаг нужно выставить во всех местах ручного выбора (сейчас одно — `mainwindow_events.cpp`).

---

#### V-L05 · Телефон: пакет применяется без предпросмотра и сразу переключает маршрут
`M/H` · волна **W1** · оценка **M**

**Причина.** `SyncViewModel.kt:111-135` вызывает `importer.apply` напрямую (превью не показывается),
`BundleImporter.apply` → `setActiveRoute` после коммита.

**Правки.**
1. `SOURCE_CODE/mobile/app/.../ui/sync/SyncViewModel.kt:108-140` — сначала `importer.preview(bundle)`,
   публиковать в `StateFlow<PendingBundle?>`, применять только после подтверждения пользователем.
2. `SOURCE_CODE/mobile/app/.../ui/sync/SyncScreen.kt` — диалог «Принять пакет: N новых подписок, M профилей,
   K предупреждений» с кнопками «Применить» / «Отмена»; предупреждения показывать списком.
3. `SOURCE_CODE/mobile/sub/.../bundle/BundleImporter.kt:52-72` — `setActiveRoute` только если
   `settings.routeChosenByUser == false`.
4. `SOURCE_CODE/mobile/app/.../SettingsAccess.kt:15-30` + `data/.../SettingsStore.kt:50-70` — флаг
   `routeChosenByUser` (по умолчанию `false`), ставится в `RouteActivator.activate` и при ручном выборе на Home.

**Код.**
```kotlin
private val _pending = MutableStateFlow<PendingBundle?>(null)
val pending: StateFlow<PendingBundle?> = _pending.asStateFlow()

private suspend fun receiveBundle(text: String): BundleApplyResult {
    val bundle = BundleCodec.decode(text).getOrElse {
        return BundleApplyResult(false, "Пакет не разобран: ${it.message}")
    }
    val preview = importer.preview(bundle)
    val answer = confirmWithUser(preview)          // suspendCancellableCoroutine + диалог
    if (!answer) return BundleApplyResult(false, "Пакет отклонён получателем")
    importer.apply(bundle)
    return BundleApplyResult(true, summaryOf(preview))
}
```

**Совместимость.** Пакеты, пришедшие по LAN, больше не применяются молча — это и есть требование.
Импорт из файла/строки (`ImportViewModel`) уже показывает превью и не меняется.

**Тест.** `SyncApplyTest` (androidTest): подсунуть бандл с 1 подпиской и «нет» в диалоге → в БД ничего не
добавлено, отправителю ушёл `ok=false` (связка с V-L03). Плюс `BundleImporterTest` на флаг `routeChosenByUser`.

**Риск.** Средний: `receiveBundle` вызывается из `scope.launch` сервиса — диалог должен подниматься на UI-потоке
через `withContext(Dispatchers.Main)`; иначе ANR. Требование зафиксировано в тесте с таймаутом.

---

#### V-L06 · Код из 6 цифр: без счётчика, задержки и ротации
`M` · волна **W1** · оценка **M**

**Причина.** `IsAuthorized` (`LanSyncProtocol.cpp:201-214`, `LanSyncProtocol.kt:89-97`) не считает неудачи;
сервис на ПК создаётся один раз и не останавливается при закрытии диалога (`mainwindow_sync.cpp:91-125`),
то есть слушает и принимает попытки бесконечно.

**Правки.**
1. Новый `AttemptLimiter` — одинаковые правила в обеих реализациях:
   `maxFailuresBeforeDelay = 3`, `delay = min(2^(n-3)·500 мс, 5 с)`, `lockoutAfter = 10`,
   `lockout = 60 с` **на источник** (`QHostAddress` на ПК, `remoteAddress` на телефоне) + общий
   «мягкий» троттлинг 20 неудач/мин на устройство.
   ПК: `SOURCE_CODE/pc/src/sync/LanSyncAttempts.h/.cpp` (+ регистрация в `pc/CMakeLists.txt`, см. D8).
   Телефон: класс в `mobile/sub/.../sync/LanSyncAttempts.kt`.
   **Почему не 5 минут глобально:** жёсткий общий lockout — рычаг DoS: любой в сети блокирует пейринг
   владельцу. Блокировка по источнику ограничена 60 с, а легитимный пользователь при этом может позвать
   пейринг с другого устройства.
2. `LanSyncProtocol.h:45-53` — добавить в `enum class Status` значение `TooManyRequests = 429` и строку
   `"Too Many Requests"` в `StatusText` (`LanSyncProtocol.cpp:43-56`); иначе на ПК нет способа ответить `429`.
3. `LanSyncService.cpp:465-475` — перед ответом `403` вызвать `attempts_.failure()`, при `!attempts_.allowed()`
   отвечать `429` с `Retry-After`; на успехе — `attempts_.success()`.
4. `LanSyncService.kt:310-318` — то же; задержку реализовать через `delay()` в корутине, не `Thread.sleep`.
5. `mainwindow_sync.cpp:121-126` — после `dialog.exec()` вызывать `lanSync->stop()` (сейчас не вызывается).
6. `LanSyncService.cpp` — по истечении `lockout` и при повторном `Start()` генерировать новый код.
7. `DOCUMENTATION/LAN_SYNC.md` §3 — описать лимиты и что окно пейринга закрывается вместе с диалогом.

**Код (общий контракт).**
```
allowed()  -> bool            // не в lockout
delayFor() -> milliseconds    // 0 до 3 неудач, дальше экспонента до 5 с
failure()                     // ++, при >= 10 -> lockoutUntil = now + 5 мин
success()                     // сброс
```
```cpp
if (!attempts_.allowed()) {
    answer(LanSync::Status::TooManyRequests, errorJson(tr("Слишком много попыток. Подождите 5 минут.")));
    return;
}
if (!LanSync::IsAuthorized(code, request.code, windowOpen())) {
    attempts_.failure();
    QThread::msleep(attempts_.delayFor());
    answer(LanSync::Status::Forbidden, errorJson(tr("Неверный код.")));
    return;
}
attempts_.success();
```

**Совместимость.** Обычный пейринг (1–2 попытки) не меняется. Добавляется `429` — телефон уже различает
любой не-200 как ошибку, менять парсер не нужно.

**Тест.** `LanSyncAttemptsTest` (C++ и Kotlin, одинаковые кейсы): 3 неудачи → задержка 0, 4-я → 500 мс,
10-я с одного адреса → lockout 60 с **только для этого адреса** (второй адрес обслуживается сразу);
успех сбрасывает счётчик. Тест `mainwindow_sync`: после закрытия диалога `isRunning() == false`.

**Риск.** Средний: задержка не должна блокировать поток сервиса. Решение: ответ `403`/`429` уходит
**немедленно**, а задержка реализуется как пауза перед `disconnectFromHost()` того же сокета
(`QTimer::singleShot(delay, socket, &QTcpSocket::disconnectFromHost)` на ПК, `delay()` перед закрытием на
телефоне). Тогда ожидание не держит ни поток, ни UI, и следующий запрос этого источника приходит уже после
паузы.

---

#### V-L07 · Таймаут «15 с» в доке против 20 с в телефоне
`L` · волна **W3** · оценка **S**

**Правки.**
1. `LanSyncService.kt:438` — `IO_TIMEOUT_MS = 15_000` (совпадает с ПК `LanSyncService.cpp:27` и `LAN_SYNC.md:45`).
2. `DOCUMENTATION/LAN_SYNC.md:45` — уточнить: «таймаут простоя (per-read), а не общий бюджет передачи».

**Совместимость.** Не влияет на протокол; медленная передача 16 МиБ по слабому Wi-Fi не рвётся, пока идут байты.

**Тест.** Кейс в `LanSyncServiceTest`: сервер, который отдаёт по 8 КиБ раз в 2 с, не обрывается; полная тишина
15 с → закрытие.

**Риск.** Низкий.

---

#### V-L08 · ПК объявляет только `255.255.255.255`
`L` · волна **W3** · оценка **S**

**Правки.**
1. `LanSyncService.cpp:255-262` — отправлять на `QHostAddress::Broadcast` **и** на broadcast-адреса интерфейсов.
2. `LanSyncService.h` — `QList<QHostAddress> beaconTargets() const;` (кэш на 5 с, чтобы не перебирать интерфейсы
   каждые 2 с).

**Код.**
```cpp
for (const auto& target : beaconTargets()) {
    beacon_->writeDatagram(compactJson(beacon), target, static_cast<quint16>(LanSync::kDefaultUdpPort));
}
// beaconTargets(): QHostAddress::Broadcast + для каждого QNetworkInterface::allInterfaces()
//   (IsUp && !IsLoopback) его QNetworkAddressEntry::broadcast() с IPv4.
```

**Совместимость.** Только расширяет доставку; дубликаты на другой стороне отсекаются по `id`.

**Тест.** Юнит-тест на `beaconTargets()` с двумя фейковыми интерфейсами через инъекцию списка адресов
(вынести в чистую функцию `BeaconTargets(const QList<BroadcastCandidate>&)`).

**Риск.** Низкий.

---

#### V-L09 · ПК отвечает на `/v1/hello` без кода, телефон требует код до маршрутизации
`L` · волна **W3** · оценка **S**

**Правки.**
1. `LanSyncService.kt:305-320` — обработать `GET /v1/hello` **до** проверки авторизации (как на ПК,
   `LanSyncService.cpp:441-450`), остальные пути — после.
2. `DOCUMENTATION/LAN_SYNC.md` — зафиксировать: `/v1/hello` без кода, данные — только то, что уже в
   широковещательном объявлении.

**Код.**
```kotlin
if (request.method == "GET" && request.path == "/v1/hello") {
    socket.getOutputStream().write(
        LanSyncProtocol.buildResponse(200, """{"ok":true,"name":${jsonString(deviceName)}}""")
            .toByteArray(Charsets.UTF_8))
    return
}
// ...дальше проверка isAuthorized(...)
```

**Совместимость.** Расширяет доступность `hello`; `/v1/bundle` остаётся под кодом.

**Тест.** `LanSyncServiceTest`: `GET /v1/hello` без заголовка кода → `200`; `GET /v1/bundle` без кода → `403`.

**Риск.** Низкий (информационная поверхность `hello` уже публична через beacon).

---

#### V-L10 · ПК на «слишком большое тело» отвечает `400`, телефон ожидает `413`
`L` · волна **W3** · оценка **S**

**Правки.**
1. `LanSyncProtocol.h:60-70` — в `Request` добавить `bool tooLarge = false;`.
2. `LanSyncProtocol.cpp:29-42` — `contentLength(rawHeaders, bool* tooLarge = nullptr)`; при превышении предела
   выставлять `*tooLarge = true` вместе с возвратом `-2`.
3. `LanSyncProtocol.cpp:118-126` — переносить флаг в `Request` (см. код ниже).
4. `LanSyncService.cpp:414-424` — маппить `tooLarge` в `Status::PayloadTooLarge`; `onReadyRead` (`:382-396`)
   уже отвечает `413` при превышении буфера — оставить как есть.

**Код.**
```cpp
// contentLength() уже различает эти два случая — отдаём признак наружу через out-параметр
bool tooLarge = false;
const long long length = contentLength(headers, &tooLarge);
if (length == -2) {
    request.tooLarge = tooLarge;
    request.error = tooLarge ? "body too large" : "malformed content length";
    return request;
}
```
```cpp
const auto status = request.tooLarge ? LanSync::Status::PayloadTooLarge : LanSync::Status::BadRequest;
```

**Совместимость.** Телефон уже различает `413` (`LanSyncService.kt:299-309`); старое поведение (`400`) он
показывает как обычную ошибку — деградация, не поломка.

**Тест.** `LanSyncProtocolTest.cpp`: `ParseRequest` с `Content-Length: 999999999999` → `tooLarge == true`;
`Content-Length: abc` → `tooLarge == false`, `error == "malformed content length"`.

**Риск.** Низкий.

---

#### V-L11 · ПК перепарсивает весь буфер на каждый `readyRead` (квадратично, до 16 МиБ)
`L` · волна **W3** · оценка **M**

**Правки.**
1. `SOURCE_CODE/pc/include/sync/LanSyncService.h:114-127` — в `Connection` добавить
   `qint64 required = -1; bool headerKnown = false;`.
2. `SOURCE_CODE/pc/src/sync/LanSyncService.cpp:410-424` — разбирать заголовки один раз, тело — один раз по
   достижении `required`.

**Код.**
```cpp
void LanSyncService::handleServerConnection(QTcpSocket *socket, Connection &connection) {
    if (connection.answered) return;

    if (!connection.headerKnown) {
        const auto probe = LanSync::ParseRequest(connection.buffer.toStdString());
        if (!probe.error.empty()) { /* ответ как сейчас */ return; }
        if (!probe.complete && probe.required == 0) return;      // заголовки ещё идут
        connection.headerKnown = true;
        connection.required = static_cast<qint64>(probe.required);
        if (connection.required < 0) connection.required = 0;
    }
    if (connection.buffer.size() < connection.required) return;  // тело ещё идёт

    const auto request = LanSync::ParseRequest(connection.buffer.toStdString());
    if (!request.error.empty() || !request.complete) { /* ответ как сейчас */ return; }
    /* … остальная логика без изменений … */
}
```

**Совместимость.** Протокол не меняется; меняется только число разборов (2 вместо N).

**Тест.** Перформанс-тест в `LanSyncProtocolTest.cpp`: 1000 вызовов `handleServerConnection` с телом 8 МиБ,
поданным по 8 КиБ, завершается и укладывается в бюджет (например, < 200 мс на релизной сборке;
замер логируется, но ассерт — по числу вызовов `ParseRequest`, которое передаётся через счётчик-хук).
Функциональный ассерт (обязательный): после подачи по кускам запрос всё равно распознан и обработан.

**Риск.** Средний: неверная работа с `required == 0` (GET без тела) может «залипнуть» — в коде выше
`headerKnown` ставится только когда заголовки полны, а `required == 0` для GET допустим и обрабатывается
сразу. Покрыть кейсами GET/POST/битый заголовок.

---

## Итог по части B

| ID | Волна | Оценка | Основная точка правки |
|---|---|---|---|
| V-L01 | W3 | S | `LanSyncProtocol.kt:251-259` |
| V-L02 | W3 | S | `LanSyncProtocol.cpp:180-200` |
| V-L03 | W1 | M | `LanSyncService.kt:330-336, 44-52` |
| V-L04 | W1 | S | `BundleImporter.cpp:480-492` + флаг в `SettingsRepo` |
| V-L05 | W1 | M | `SyncViewModel.kt:108-140` |
| V-L06 | W1 | M | `LanSyncProtocol.{h,cpp}` + `mainwindow_sync.cpp:121-126` |
| V-L07 | W3 | S | `LanSyncService.kt:436-442` |
| V-L08 | W3 | S | `LanSyncService.cpp:255-262` |
| V-L09 | W3 | S | `LanSyncService.kt:305-320` |
| V-L10 | W3 | S | `LanSyncProtocol.h:60-70`, `LanSyncService.cpp:414-424` |
| V-L11 | W3 | M | `LanSyncService.{h,cpp}:410-424` |
