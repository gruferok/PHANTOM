# B. LAN-синхронизация (V-L01…V-L11)

Две реализации одного протокола: ПК — `SOURCE_CODE/pc/src/sync/LanSyncProtocol.cpp` +
`SOURCE_CODE/pc/src/sync/LanSyncService.cpp`; телефон —
`SOURCE_CODE/mobile/sub/src/main/kotlin/app/phantom/sub/sync/LanSyncProtocol.kt` + `LanSyncService.kt`.
Спецификация — `DOCUMENTATION/LAN_SYNC.md`.

Дефекты распадаются на три группы, и их **нельзя** чинить в порядке номеров:

1. **Разбор входа** (V-L01, V-L02, V-L11, N2) — здесь сегодня падения и квадратичное чтение.
2. **Исход применения** (V-L03, V-L05, V-L04) — здесь молча теряются данные; это волна W1, потому что
   «синхронизация прошла успешно» при неизменённой базе — потеря данных, а не косметика протокола.
3. **Гигиена протокола** (V-L07…V-L10) — обнаружение, таймауты, лимиты.
4. **Авторизация** (V-L06, V-L09) — но V-L06 в волне W1: незащищённый перебор кода — это доступ к чужим
   подпискам, а не косметика.

**Порядок внутри волны W3:** V-L01 → V-L02 → N2 → V-L11 (разбор) → V-L07 (таймаут) → V-L08 → V-L10 (обнаружение
и размер) → V-L09 (hello до авторизации).

**Волна W1:** V-L03 → V-L04 → V-L05 → V-L06. V-L03 вводит тип `BundleApplyResult`, который используют
V-L04/V-L05, поэтому он идёт первым; V-L06 не зависит от W3 (счётчик неудач считает только `/v1/bundle`,
а путь `/v1/hello` его не касается) — иначе получилась бы та же инверсия волн, что в первой редакции плана.

**Общая инфраструктура.** `LanSyncProtocolTest` существует на обеих сторонах
(`pc/tests/LanSyncProtocolTest.cpp`, `mobile/sub/src/test/.../LanSyncProtocolTest.kt`) и держит одинаковые
кейсы. Все новые кейсы добавляются в **оба** файла с одинаковыми именами — это и есть механизм I2 (один формат
для обеих сторон).

## Общий примитив: `BundleApplyResult`

```kotlin
// mobile/sub/.../bundle/BundleApplyResult.kt
enum class BundleApplyStatus { APPLIED, REJECTED, FAILED }

data class BundleApplyResult(
    val status: BundleApplyStatus,
    val reason: String? = null,     // текст для пользователя, не для лога
)
```
```cpp
// pc/include/configs/import/BundleApplyResult.h
struct BundleApplyResult {
    enum class Status { Applied, Rejected, Failed };
    Status status = Status::Failed;
    QString reason;                 // показывается в диалоге синхронизации
};
```
`REJECTED` — «пакет понятен, но применять нельзя» (нет прав, версия 0, битые правила): ответ `409/422`, ничего
не изменено. `FAILED` — «сломалось по дороге» (БД, диск): ответ `500`. Сегодня обе стороны отвечают `200`
во всех случаях — это V-L03.

---

## V-L01 · Телефон: отрицательный `Content-Length` в ответе роняет клиент
`M` · волна **W3** · оценка **S** · зависит от: —

**Причина.** `LanSyncProtocol.kt:250-262` (`parseResponse`) читает длину через `toIntOrNull()`. Для
`Content-Length: -5` это даёт `-5`, проверка `bytes.size - bodyStart < declared` проходит (отрицательное
меньше любого остатка), и дальше выполняется `String(bytes, bodyStart, -5, Charsets.UTF_8)` — это
`IndexOutOfBoundsException`, а не `IOException`. В `LanSyncService.kt:384-388` перехватывается только
`IOException`, поэтому исключение вылетает из корутины сканирования: телефон падает от одного ответа
подделанного «ПК» (beacon легко подделать, V-L07). ПК на тот же вход не падает, но и не ошибается: `-5`
превращается в `-2` в `contentLength` (`LanSyncProtocol.cpp:30-42`) и трактуется как «заголовка нет» —
тело до закрытия (V-L02).

Вторая половина расхождения — отсутствие `Content-Length` у `POST`: `LanSyncProtocol.kt:151-153` считает
пустой заголовок длиной `0`, то есть запрос с телом, но без длины, молча превращается в пустое тело, и
ошибка всплывает позже как «не JSON». Ни на одной стороне нет `411`.

**Правки.**
1. `LanSyncProtocol.kt:250-262` — разбирать длину как `Long` с явной проверкой «только цифры»:
   нецифры/переполнение → `error = "malformed content length"`; `> MAX_BODY_BYTES` → `"body too large"`;
   `> available` → `"truncated body"`. Ни одного `String(..., count, ...)` с непроверенным `count`.
2. `LanSyncProtocol.kt:151-158` (`parseRequest`) — `POST` без `content-length` → `error = "length required"`;
   `GET` с непустым телом → `"unexpected body"`. Это ужесточение только для битых запросов.
3. `LanSyncService.kt:300-304` — `"length required"` → `411`, `"unexpected body"` → `400` (сейчас любой
   текст ошибки даёт `400`, если не содержит `too large`).
4. `LanSyncService.kt:384-388` — ловить не только `IOException`, но и `RuntimeException` с записью в лог:
   разбор чужого ответа не должен ронять корутину, даже если правка п. 1 что-то пропустит.

**Код.**
```kotlin
// parseResponse
val declared: Long
if (length.isEmpty()) {
    declared = (bytes.size - bodyStart).toLong()          // ответ до закрытия соединения
} else {
    if (length.any { it !in '0'..'9' }) return LanSyncResponse(error = "malformed content length")
    declared = length.toLongOrNull() ?: return LanSyncResponse(error = "malformed content length")
    if (declared > LanSync.MAX_BODY_BYTES) return LanSyncResponse(error = "body too large")
    if ((bytes.size - bodyStart).toLong() < declared) return LanSyncResponse(error = "truncated body")
}
val body = String(bytes, bodyStart, declared.toInt(), Charsets.UTF_8)
```

**Совместимость.** ПК-сервер всегда пишет `Content-Length` (`LanSyncProtocol.cpp:155-168`), ПК-отправитель —
тоже, поэтому корректные пары не меняются. `411` на `POST` без длины — новое поведение, но такого запроса
сейчас никто не шлёт (телефон и ПК пишут длину всегда).

**Тест.** `LanSyncProtocolTest` (Kotlin): `responseNegativeLength`, `responseMalformedLength`,
`responseOverCap`, `postWithoutLengthIs411`, `getWithBodyIs400` — последние два через `LanSyncServiceTest` с
фейковым сокетом. Те же имена кейсов в `LanSyncProtocolTest.cpp` (там уже есть `responseNegativeLength` в
плане V-L02 — один и тот же список кейсов на два файла, это механизм I2).

**Риск.** Низкий: меняется обработка заведомо битых сообщений.

---

## V-L02 · ПК: битый `Content-Length` в ответе трактуется как «тело до закрытия»
`M` · волна **W3** · оценка **S** · зависит от: V-L01 (общие кейсы тестов)

**Причина.** `LanSyncProtocol.cpp:170-199` (`ParseResponse`): `contentLength(headers)` возвращает `-1`, если
заголовка нет, и `-2`, если значение не число (`:30-42`). `ParseResponse` проверяет только `length >= 0`, то
есть `-2` неотличим от `-1`, и тело берётся до конца буфера. Ответ с `Content-Length: -5` или
`Content-Length: 12x` проходит как валидный с телом произвольной длины — ошибка протокола скрыта.
`ParseRequest` эту разницу уже различает (`:122-127`), поэтому расхождение внутреннее: один и тот же
`contentLength` используется по-разному.

**Что нашлось при проверке сверх карточки.** В `contentLength` (`:31-42`) длина больше `kMaxBodyBytes`
тоже возвращается как `-2` («не число»). Из этого следует, что ветка `length > kMaxBodyBytes` в
`ParseRequest` (`:123-126`, ответ `"body too large"`) **недостижима**: до неё не доходит ни одно значение.
Поэтому ПК на объявленное слишком большое тело отвечает `400 malformed content length`, а телефон на то же
самое — `413` (V-L10). Иными словами, V-L10 нельзя починить в `LanSyncService.cpp`: сначала надо перестать
смешивать «не число» и «слишком много» в одном `-2`.

**Правки.**
1. `LanSyncProtocol.cpp:31-42` — `contentLength` перестаёт быть тремя значениями в одном `long long`:
   возвращает `struct { bool present; bool valid; long long value; }` (или `std::optional<long long>` +
   отдельный `hasContentLength`). Иначе «слишком много» и «не число» неразличимы, и мёртвая ветка
   `:123-126` остаётся мёртвой.
2. `LanSyncProtocol.cpp:170-199` — различать три случая: заголовка нет (`length == -1`, тело до закрытия
   соединения — это законный HTTP/1.0-стиль, которым отвечают не все, но который мы принимаем),
   значение битое (`-2` или `< -1`) → `error = "malformed content length"`, значение больше `kMaxBodyBytes`
   → `"body too large"` (сейчас такой ветки в `ParseResponse` нет вовсе).
3. Хелпер `bool hasContentLength(const std::string &rawHeaders)` рядом с `contentLength` — чтобы условие
   «заголовок есть» не выводилось из знака результата.
4. `LanSyncProtocol.cpp:118-130` (`ParseRequest`) — привести к тем же трём случаям (сейчас `length == -2`
   уже ошибка, но текст `"malformed content length"` отличается от `"malformed content-length"` в
   телефоне; выровнять написание, иначе тесты паритета сравнивают строки). После п. 1 ветка
   `:123-126` становится достижимой, и объявленное слишком большое тело наконец получает `413`.

**Код.**
```cpp
const bool hasLength = hasContentLength(headers);
const long long length = contentLength(headers);
const auto available = raw.size() - (headerEnd + 4);
if (hasLength && length < 0) { response.error = "malformed content length"; return response; }
if (hasLength && static_cast<std::size_t>(length) > kMaxBodyBytes) {
    response.error = "body too large";
    return response;
}
if (hasLength && static_cast<std::size_t>(length) > available) { response.error = "truncated body"; return response; }
response.body = raw.substr(headerEnd + 4, hasLength ? static_cast<std::size_t>(length) : std::string::npos);
```

**Совместимость.** Собственные ответы ПК всегда содержат корректный `Content-Length`
(`BuildResponse`, `:155-168`), ответы телефона — тоже, поэтому штатный обмен не меняется. Меняется приём
ответов от сторонних/битых реализаций: раньше — «тело произвольной длины», теперь — ошибка.

**Тест.** `LanSyncProtocolTest.cpp`: `responseNegativeLength`, `responseMalformedLength`, `responseOverCap`,
`responseWithoutLength` (положительный кейс: тело до закрытия). Первые три имени повторяются в Kotlin-тесте
(V-L01) — один список кейсов на обе реализации.

**Риск.** Низкий.

---

## V-L03 · Телефон: результат применения пакета игнорируется, ответ всегда `200 {"ok":true}`
`M` · волна **W1** · оценка **M** · зависит от: —

**Причина.** `LanSyncService.kt:334-338` получает от `bundleReceiver` строку «Пакет не применён: …»,
пишет её в лог (`say(line)`) и всё равно отвечает `200 {"ok":true}`. Отправитель на `200` докладывает
«Отправлено» (`LanSyncService.cpp:535-537`), хотя на приёмнике ничего не изменилось. Симметрии нет: когда
пакет принимает **ПК**, ошибка импорта возвращается как `failure` и превращается в `transferFinished(ok=false)`
с текстом (`LanSyncService.cpp:546-552`).

**Правки.**
1. `src/sync/LanSyncService.kt` (телефон) — `bundleReceiver` возвращает `BundleApplyResult`
   (`APPLIED | REJECTED | FAILED`) вместо строки; ответ: `APPLIED → 200`, `REJECTED → 422`,
   `FAILED → 500`, тело `{"ok": bool, "error": "текст"}`. Тип — часть общего `BundleApplyResult`
   (см. выше).
2. `src/sync/LanSyncService.cpp:528-537` (ветка `Kind::Push`) — после `response.status == 200` разобрать тело и
   при `ok == false` вызвать `finishClient(peerId, false, reason)`; сейчас ветка молча считает «Отправлено».
3. `src/ui/phantom/DialogLanSync.cpp:271-282` (`onTransferFinished`) — уже показывает «Failed: …»; правок не
   требует, но тест должен проверять именно эту строку.
4. Телефон-отправитель (`LanSyncService.kt:382-406`) — уже разбирает статус и тело; проверить, что `422`
   попадает в `error` с текстом, а не в «HTTP 422».

**Код (телефон).**
```kotlin
val result = bundleReceiver(request.body)
val status = when (result.status) {
    BundleApplyStatus.APPLIED -> 200
    BundleApplyStatus.REJECTED -> 422
    BundleApplyStatus.FAILED -> 500
}
LanSyncProtocol.buildResponse(status, buildOkBody(result))
```
```cpp
// LanSyncService.cpp, ветка Push после успешного статуса
const auto document = QJsonDocument::fromJson(QByteArray::fromStdString(response.body));
const auto ok = document.isObject() && document.object().value("ok").toBool(true);
if (!ok) {
    const auto reason = document.isObject() ? document.object().value("error").toString()
                                             : tr("The other device did not apply the package.");
    finishClient(connection.peerId, false, reason);
    return;
}
finishClient(connection.peerId, true, tr("Sent."));
```

**Совместимость.** Старый ПК-отправитель с новым телефоном: `422/500` он уже трактует как ошибку и
показывает `error` из тела (`LanSyncService.cpp:517-531`) — то есть молчаливого успеха не будет и в смешанной
паре. Новый ПК со старым телефоном: `ok` в теле отсутствует → `toBool(true)` → «Отправлено», как раньше.

**Тест.** `LanSyncServiceTest` (Kotlin, JVM): приёмник вернул `REJECTED` → ответ `422`, тело содержит текст.
`LanSyncServiceTest` (C++): push получает `200 {"ok":false,"error":"…"}` → `transferFinished(ok=false)` с этим
текстом; `200 {"ok":true}` → `ok=true`.

**Риск.** Средний: меняется тип `bundleReceiver` (единственный продовый вызывающий — `MainWindow`) и
поведение ветки push; покрыто тестами обеих сторон с одинаковыми именами кейсов.

---

## V-L04 · Пакет перезаписывает активный маршрут — и обе стороны врут о том, что это не так
`M/H` · волна **W1** · оценка **M** · зависит от: V-L03

**Что проверено.** `src/configs/import/BundleImporter.cpp:474-492`: если в пакете у профиля `active == true`,
`current_route_id` присваивается безусловно (единственное условие — `current_route_id != profileID`), затем
`Save()` и `report.activeRouteChanged = true` (`:487`). Комментарий прямо над этим местом (`:474-478`)
утверждает обратное: «Applied only if this side has not been told otherwise since — the same rule the phone's
importer uses: a bundle never silently re-routes a device that already chose». Флага, о котором говорит
комментарий, нет ни на одной стороне: телефон делает то же самое —
`mobile/sub/…/bundle/BundleImporter.kt:58-69` (`activeRouteId?.let { setActiveRoute(it) }` сразу после
коммита транзакции, id приходит из `:215-235`).

**Причина (исправлено против карточки).** Карточка говорила «на ПК перезаписывается, на телефоне — нет».
Проверка: перезаписывается **на обеих** сторонах; различие только в том, что телефон откладывает запись
активного маршрута до успешного коммита (`:58-69`) и потому не оставляет полуприменённого состояния.
Опаснее всего третье: `report.activeRouteChanged` **не читает никто** — ни UI, ни ответ на `POST /v1/bundle`
(единственное упоминание в коде — объявление `include/configs/import/BundleImporter.h:42` и присваивание
`:487`). То есть сигнал «вас перенаправили» производится и выбрасывается, а комментарий уверяет читателя, что
перенаправления и не было. Комментарий, описывающий защиту, которой нет, — худший вид дефекта: он
останавливает того, кто мог бы его найти.

**Правки.**
1. `include/database/SettingsRepo.h` — `bool routeChosenByUser = false;` + ключ `route_chosen_by_user`
   (по образцу соседних `bool`-настроек; таблица `settings`, `SettingsRepo.cpp`).
2. **Один** сеттер вместо трёх прямых присваиваний: `SettingsRepo::SetActiveRouteByUser(int id)` ставит
   `current_route_id`, `routeChosenByUser = true`, `Save()`. Заменить все ручные пути:
   `mainwindow_events.cpp:159-160`, `mainwindow_setup.cpp:1162-1163`, `dialog_manage_routes.cpp:281`.
   (Карточка называла только первый — их три, и четвёртый появится, если оставить прямые присваивания.)
3. `BundleImporter.cpp:474-492` — применять `active` только при `!routeChosenByUser`; иначе маршрут
   добавляется, `activeRouteChanged` остаётся `false`, а в отчёт пишется `note`.
4. `report.activeRouteChanged` довести до пользователя: строка в `DialogLanSync`/`MW_show_log` и поле
   `activeRouteChanged` в теле ответа `POST /v1/bundle` (это же тело нужно V-L03), чтобы отправитель видел
   «на приёмнике активный маршрут сменён».
5. Телефон — симметрично: `routeChosenByUser` в `SettingsStore` (`mobile/data/…/SettingsStore.kt:58`),
   ставится в `RouteActivator.kt:14` (единственный пользовательский путь), проверяется в
   `BundleImporter.kt:69`. Без этого п. 3 даёт паритет только на бумаге.

**Код.**
```cpp
if (source.value("active").toBool()) {
    if (const int id = findRouteProfileId(name); id >= 0) {
        if (!settings->routeChosenByUser && settings->current_route_id != id) {
            settings->current_route_id = id;
            settings->Save();
            report.activeRouteChanged = true;          // теперь это поле кто-то читает
        } else if (settings->routeChosenByUser) {
            report.note = tr("Route \"%1\" added; the active route was left alone.").arg(name);
        }
    }
}
```

**Совместимость.** Для нового пользователя (`routeChosenByUser == false`) пакет по-прежнему задаёт активный
маршрут — сценарий «настроил на телефоне, пришёл на чистый ПК» не ломается. Меняется только случай, когда
на приёмнике маршрут уже выбирали руками.

**Тест.** `BundleImportActiveRouteTest`: (а) флаг `false` → `current_route_id` сменился, `activeRouteChanged`;
(б) флаг `true` → id не изменился, `note` непустой, маршрут в списке есть; (в) телефон:
`BundleImporterTest` — то же с `RouteActivator`-путём; (г) `grep`-ассерт: прямых `current_route_id =`
вне `SettingsRepo` не осталось.

**Риск.** Средний: три UI-точки переходят на сеттер, и одна из них (`mainwindow_setup.cpp`) строит меню
маршрутов — там нужно не потерять `setChecked`.

---

## V-L05 · Телефон: входящий пакет применяется без подтверждения
`M/H` · волна **W1** · оценка **M** · зависит от: V-L03

**Причина.** `SyncViewModel.kt:108-140` применяет пакет сразу. Любой, кто знает код (или поймал его из
beacon-окна), может заменить маршрутизацию на телефоне без ведома пользователя. На ПК диалог подтверждения
есть; на телефоне — нет, то есть две стороны одного протокола ведут себя по-разному (нарушение I2).

**Правки.**
1. `SyncViewModel.kt:108-140` — перед применением выставить `state = AwaitingConfirmation(preview)` и
   дождаться решения пользователя (`CompletableDeferred<Boolean>`).
2. `SOURCE_CODE/mobile/app/src/main/kotlin/app/phantom/mobile/ui/sync/SyncScreen.kt` — диалог с предпросмотром
   (сколько подписок, маршрутов, что станет активным) и кнопками «Применить» / «Отмена».
3. Отмена → `BundleApplyResult(REJECTED, "пользователь отклонил пакет")` → отправитель видит ошибку
   (замыкается с V-L03).

**Код.**
```kotlin
private val confirmation = MutableStateFlow<CompletableDeferred<Boolean>?>(null)

suspend fun onBundleReceived(preview: BundlePreview): BundleApplyResult {
    val decision = CompletableDeferred<Boolean>()
    confirmation.value = decision
    _preview.value = preview
    val accepted = withTimeoutOrNull(PREVIEW_TIMEOUT_MS) { decision.await() } ?: false
    confirmation.value = null
    if (!accepted) return BundleApplyResult(REJECTED, "пользователь отклонил пакет")
    return bundleReceiver.apply(preview)
}
```

**Совместимость.** Поведение меняется только для входящих пакетов; исходящие не затрагиваются. Таймаут
предпросмотра (30 с) не даёт зависшему сокету держать сервис.

**Тест.** `SyncViewModelTest` (JVM): `apply` не вызывается до подтверждения; отмена → `REJECTED` и
`LanSyncService` ответил `422`; таймаут → `REJECTED`.

**Риск.** Средний: добавляется состояние в UI; тест покрывает оба исхода.

---

## V-L06 · ПК: неверные коды не ограничены, сервис живёт после закрытия диалога
`M` · волна **W1** · оценка **M** · зависит от: —

**Причина.** `LanSyncProtocol.cpp:201-215` (`IsAuthorized`) сравнивает код, но никакого счётчика нет:
6-значный код перебирается за 10^6 попыток, а локальная сеть это позволяет. Плюс
`mainwindow_sync.cpp:121-125` закрывает диалог, не останавливая `LanSyncService`, — сервис продолжает
слушать и после того, как пользователь закончил.

**Правки.**
1. `SOURCE_CODE/pc/include/sync/LanSyncAttempts.h` + `src/sync/LanSyncAttempts.cpp` — счётчик **на источник**
   (`QHostAddress`): окно 5 минут, задержка `min(2^(n-3)·1000, 5000)` мс после 3-й неудачи, блокировка
   **60 секунд** после 10-й, `reset()` при успехе. Класс без Qt-сети — тестируется юнит-тестом.
   Регистрация в `pc/CMakeLists.txt` (D8).
2. `LanSyncService.cpp` (`handleServerConnection`, ветка авторизации `/v1/bundle`) — на неверный код
   `attempts.Fail(peer)`; ответ отправляется **немедленно**, а пауза делается через
   `QTimer::singleShot(delay, socket, &QTcpSocket::disconnectFromHost)` — не `msleep`, иначе встанет поток
   сервиса.
3. При активной блокировке источника: `429 Too Many Requests` + `Retry-After: <секунды>`, код не проверяется
   вовсе; для остальных адресов сервис работает нормально.
4. `src/ui/mainWindow/mainwindow_sync.cpp:121-125` — после `dialog.exec()` вызвать `lanSync->stop()`; при повторном открытии —
   новый `start()` и новый код (`rotateCode()`).
5. Ротация кода после блокировки: тот же код, который 10 раз не подошёл, не должен оставаться валидным после
   паузы.

**Код.**
```cpp
class LanSyncAttempts {
public:
    // Ключ — адрес источника: жёсткая общая блокировка была бы рычагом DoS
    // (любой в сети мог бы заблокировать пейринг владельцу на 5 минут).
    bool Allowed(const QHostAddress &peer, QDateTime now) const;
    int  Fail(const QHostAddress &peer, QDateTime now);   // возвращает паузу в мс (0 — без паузы)
    void Success(const QHostAddress &peer);
private:
    struct State { QList<QDateTime> failures; QDateTime lockoutUntil; };
    QHash<QHostAddress, State> states_;                    // чистится по таймеру (окно 5 мин)
    static constexpr int kLockoutAfter = 10;
    static constexpr int kLockoutSeconds = 60;
    static constexpr int kWindowSeconds = 300;
};
```
```cpp
// handleServerConnection, ветка /v1/bundle
if (!attempts_.Allowed(socket->peerAddress(), QDateTime::currentDateTime())) {
    answer(LanSync::Status::TooManyRequests, errorJson("too many attempts"));   // 429 + Retry-After
    return;
}
if (!LanSync::IsAuthorized(expectedCode, request.code, pairingWindowOpen())) {
    const int delayMs = attempts_.Fail(socket->peerAddress(), QDateTime::currentDateTime());
    answer(LanSync::Status::Forbidden, errorJson("invalid code"));
    if (delayMs > 0) {
        QTimer::singleShot(delayMs, socket, &QTcpSocket::disconnectFromHost);
    }
    return;
}
attempts_.Success(socket->peerAddress());
```
(статус `429` уже объявлен в `LanSync::Status` на телефоне; на ПК добавляется в enum `Status` и
`StatusText`.)

**Совместимость.** Легитимный пейринг: 0–1 промах, пауз нет. Блокировка — только для адреса, который
перебирает; второй адрес (например, второй телефон) обслуживается сразу. Сервис больше не остаётся
запущенным после закрытия диалога — это видимое улучшение приватности.

**Тест.** `pc/tests/LanSyncAttemptsTest.cpp` (R14): 3 неудачи → 0 мс, 4-я → 1000 мс, 10-я → блокировка на
60 с; `Allowed` для другого адреса — `true` даже во время блокировки; `Success` сбрасывает; через 61 с
блокировка снята; старые неудачи выпадают за окно. `LanSyncServiceTest`: 10 неверных кодов → `429`,
соединение закрыто, а `/v1/bundle` с верным кодом с другого адреса проходит.

**Риск.** Низкий: задержка не блокирует поток (она в `QTimer`), блокировка ограничена одним адресом.

---

## V-L07 · Разные таймауты: телефон 20 с, ПК 15 с
`L` · волна **W3** · оценка **S** · зависит от: —

**Причина.** `LanSyncService.kt:438` (`IO_TIMEOUT_MS = 20_000`) против ПК `kConnectionTimeoutMs = 15000`
(`LanSyncService.cpp:27`), при этом `DOCUMENTATION/LAN_SYNC.md:45` обещает 15 с. В смешанной паре ПК рвёт соединение раньше, чем телефон считает попытку
провалившейся, и в логе обеих сторон — «таймаут» без причины.

**Правки.**
1. `LanSyncService.kt:438` — `IO_TIMEOUT_MS = 15_000`.
2. `LanSyncProtocol.h` — вынести `kIdleTimeoutMs = 15'000` рядом с прочими константами и использовать в
   `LanSyncService.cpp` вместо локальной константы.
3. `DOCUMENTATION/LAN_SYNC.md:45` — зафиксировать: таймаут **простоя**, а не общий; отсчитывается от последнего
   байта.

**Совместимость.** Уже выпущенные версии с 20 с работают: победит меньший таймаут, поведение — как сейчас.

**Тест.** `LanSyncProtocolTest` (обе стороны): кейс `idleTimeout` на сокете-заглушке проверяет, что константа
одна (`LanSync::kIdleTimeoutMs` используется в сервисе — grep-ассерт в ctest).

**Риск.** Нет.

---

## V-L08 · ПК: beacon уходит только на `255.255.255.255`
`L` · волна **W3** · оценка **S** · зависит от: —

**Причина.** `LanSyncService.cpp:255-263` (`sendBeacon`) шлёт на `QHostAddress::Broadcast`. На машине с
несколькими интерфейсами (VPN, докер-бридж, Wi-Fi) глобальный broadcast уходит не в тот интерфейс, и телефон
в той же Wi-Fi сети устройство не видит. Телефонная реализация перебирает интерфейсы
(`LanSyncService.kt:188-200`, `broadcastAddresses()`), но — проверено — считает список **один раз** перед
входом в цикл (`:190`), поэтому смена сети (Wi-Fi → точка доступа) не подхватывается до перезапуска
сервиса. То есть расхождение не «перебор vs broadcast», а «статический снимок на телефоне vs глобальный
адрес на ПК».

**Сверх карточки.** Возврат `writeDatagram` (`:262-263`) не проверяется: неудачная отправка (нет маршрута до
адреса, отказ в broadcast) не оставляет ни строки в логе, поэтому «телефон не видит ПК» диагностируется
только догадками. Это чинится одной строкой, и без неё проверка V-L08 после правки будет такой же слепой.

**Правки.**
1. `LanSyncService.cpp:255-263` — собирать адреса из `QNetworkInterface::allInterfaces()`
   (`QNetworkInterface::IsUp && !IsLoopback`), брать `QNetworkAddressEntry::broadcast()` для IPv4; отправлять
   на каждый; если список пуст — фолбэк на `QHostAddress::Broadcast`.
2. Кэшировать список интерфейсов на 30 с (`QNetworkInterface` дорогой на каждый beacon раз в 2 с) и
   **пересобирать при смене сети**: `QNetworkInformation::reachabilityChanged` (Qt 6.1+) или таймер-кэш;
   телефону — то же самое (`broadcastAddresses()` внутрь цикла, а не до него, `:190`).
3. Проверять возврат каждой отправки: `if (!sent) LOG_WARN("[sync] beacon to %1 failed: %2")` — один раз на
   адрес, не каждый beacon (иначе лог станет шумом).

**Код.**
```cpp
for (const auto& address : broadcastAddresses()) {
    beacon_->writeDatagram(payload, address, static_cast<quint16>(LanSync::kDefaultUdpPort));
}
```

**Совместимость.** Формат датаграммы не меняется; на однопользовательской машине поведение идентично.

**Тест.** `LanSyncBeaconTest` (C++, без сети): `broadcastAddresses()` на подставленном списке интерфейсов
возвращает адреса направленного broadcast и не возвращает loopback/VPN без broadcast.

**Риск.** Низкий: дубли датаграмм отбрасываются по `id` пира (`:280-300`).

---

## V-L09 · `/v1/hello` — три разных ответа на один запрос (нарушение I2)
`L` · волна **W3** · оценка **S** · зависит от: —

**Причина.** Эндпоинт реализован по-разному в трёх местах сразу:

1. **Код.** ПК обслуживает `hello` **до** проверки кода (`LanSyncService.cpp:438-448`); телефон проверяет
   код раньше маршрутизации (`LanSyncService.kt:310-318`). Уточнение против карточки: «получает `403`» верно
   не всегда. `isAuthorized` (`LanSyncProtocol.kt:89-97`) при открытом окне сопряжения возвращает `true`,
   поэтому во время пятиминутного окна `GET /v1/hello` без кода проходит, а после его закрытия — отвечает
   `403`. Поведение одного и того же запроса зависит от времени, и это хуже, чем стабильный `403`: код,
   написанный и проверенный в окне сопряжения, перестаёт работать позже.
2. **Тело.** ПК отдаёт `{app, v, id, name, platform, code_required}`
   (`LanSyncService.cpp:331-340`); телефон — `{"ok":true,"name":…}` (`LanSyncService.kt:319-321`).
3. **Документация.** `DOCUMENTATION/LAN_SYNC.md:68` описывает `{"ok":true,"name":"…"}` — то есть спеку
   выполняет телефон, а ПК — нет, и при этом спеку не выполняет телефон в части «без кода» (в спеке про код
   не сказано вовсе).

Сегодня `hello` не запрашивает **никто** из продакшн-кода (проверено: `grep -rn "v1/hello"` даёт только
`LanSyncService` обеих сторон и тесты телефона), поэтому дефект латентный — и это аргумент закрыть его до
того, как появится первый вызывающий.

**Правки.**
1. **Канон тела — вариант ПК** (в нём есть то, ради чего эндпоинт существует: подтверждение, что за
   адресом из beacon’а то самое устройство — `id`, `name`, `platform`, `code_required`). Спека
   `LAN_SYNC.md:68` переписывается под него, телефон отдаёт те же поля.
2. `LanSyncService.kt:309-317` — `GET /v1/hello` обслуживается **до** проверки кода; код требуется на
   `/v1/bundle`. Счётчик неудач (V-L06) считается только на `/v1/bundle`.
3. Неизвестный путь → `404` **без** кода на обеих сторонах (ПК: `:450-452`; телефон: сейчас до `else` не
   доходит без кода).

**Код (телефон).**
```kotlin
private fun helloJson(): String = """{"app":"phantom","v":$PROTOCOL_VERSION,"id":${jsonString(selfId)},
    "name":${jsonString(deviceName)},"platform":"android","code_required":${!_pairingWindowSecondsLeft.value.let { it > 0 }}}"""
    .replace("\n", "")

// в serve(): до isAuthorized
if (request.method == "GET" && request.path == "/v1/hello") {
    socket.getOutputStream().write(LanSyncProtocol.buildResponse(200, helloJson()).toByteArray())
    return
}
```

**Совместимость.** Ничего не ломается: вызывающих нет. Если появится внешний клиент, он увидит более полный
ответ; поля `ok` в каноне нет — телефон его и не отдавал ни одному продовому клиенту.

**Тест.** `LanSyncServiceTest.kt` и `LanSyncServiceTest` (C++), одинаковые имена кейсов:
`helloWithoutCodeIs200`, `helloBodyHasIdentity` (сравнение множества ключей с каноном),
`bundleWithoutCodeIs403`, `unknownPathWithoutCodeIs404`.

**Риск.** Низкий: эндпоинт без вызывающих; единственное, что реально меняется, — телефон перестаёт отвечать
`403` на `hello`.

---

## V-L10 · Одни и те же ошибки разбора: телефон отвечает `413`, ПК — `400`
`L` · волна **W3** · оценка **S** · зависит от: V-L02

**Причина.** Пределы реализованы на обеих сторонах и совпадают по смыслу: `kMaxHeaderBytes` = 16 КиБ,
`kMaxBodyBytes` = 16 МиБ, ошибки `message too large` / `headers too large` / `body too large`
(`LanSyncProtocol.cpp:75-92`, `:122-126`; телефон — `LanSyncProtocol.kt:125`, `:158`, `:191`). Расходятся
**коды ответа**. Телефон выводит статус из текста ошибки — `error.contains("too large")` → `413`, иначе
`400` (`LanSyncService.kt:300-304`). ПК отвечает `400` на **любую** ошибку разбора
(`LanSyncService.cpp:415-418`); `413` на ПК достижим только из отдельной проверки размера сокетного буфера
(`:391-399`), то есть уже после того, как байты пришли, и с другим текстом.

Практическое следствие небольшое, но это ровно тот класс, который ловит I2: один и тот же вход даёт разные
коды на двух сторонах, и клиент, различающий «слишком большой» и «битый» по коду, ведёт себя по-разному в
зависимости от того, кто принял пакет.

**Правки.**
1. `LanSyncService.cpp:415-418` — выводить статус из ошибки разбора тем же правилом, что у телефона:
   `message too large` / `headers too large` / `body too large` → `PayloadTooLarge` (413), остальное →
   `BadRequest`.
2. `LanSyncService.cpp:391-399` — оставить как есть (это последняя линия защиты до разбора) и переиспользовать
   тот же текст ошибки, чтобы клиент не различал два источника 413.
3. `DOCUMENTATION/LAN_SYNC.md` — добавить таблицу «ошибка разбора → код» с требованием паритета
   (её отсутствие и позволило кодам разойтись).

**Код.**
```cpp
if (!request.error.empty()) {
    const auto message = QString::fromStdString(request.error);
    const bool tooLarge = message.contains(QLatin1String("too large"));
    answer(tooLarge ? LanSync::Status::PayloadTooLarge : LanSync::Status::BadRequest, errorJson(message));
    return;
}
```

**Совместимость.** Успешные пути не затрагиваются. Старый клиент трактует любой `4xx` как «не удалось»; тела
ошибок не меняются. `413` вместо `400` — уточнение кода, не смена семантики.

**Тест.** `LanSyncProtocolTest` (C++): `oversizeBodyIs413` (`Content-Length: 33554432`), `oversizeHeadersIs413`
(17 КиБ без терминатора), `malformedContentLengthIs400`, `badRequestLineIs400`. Те же имена кейсов на
телефоне: у телефона все четыре уже проходят — тест фиксирует паритет, а не новое поведение.

**Риск.** Низкий: правка одного маппинга в ветке битых запросов.

---

## V-L11 · ПК: запрос разбирается заново на каждый `readyRead`
`L` · волна **W3** · оценка **M** · зависит от: V-L02

**Причина.** `LanSyncService.cpp:412-420` вызывает `LanSync::ParseRequest(connection.buffer)` на каждый
пришедший фрагмент, а `ParseRequest` заново ищет `\r\n\r\n` и заново разбирает заголовки с начала. Для
пакета в 16 МиБ и MTU 1500 это ~11 000 полных проходов по буферу — O(n²) на одном соединении. На телефоне
этого нет: `LanSyncProtocol.readMessage` (`:189-230`) читает инкрементально и запоминает `required`, поэтому
дефект только у ПК-сервера.

**Правки.**
1. `SOURCE_CODE/pc/include/sync/LanSyncService.h` — в `Connection` добавить `bool headerKnown = false;`,
   `std::size_t required = 0;`.
2. `LanSyncService.cpp:412-420` — если `!headerKnown`: разобрать один раз; при `error` — ответить; при
   `complete` — обработать; иначе запомнить `required` и `headerKnown = true`. Если `headerKnown` —
   сравнивать `buffer.size()` с `required` и не разбирать до готовности.

**Код.**
```cpp
void LanSyncService::handleServerConnection(QTcpSocket *socket, Connection &connection) {
    if (connection.answered) return;

    if (!connection.headerKnown) {
        const auto request = LanSync::ParseRequest(connection.buffer.toStdString());
        if (!request.error.empty()) return answerError(socket, connection, request.error);
        if (request.complete) return answerRequest(socket, connection, request);
        connection.required = request.required;      // требует только заголовков
        connection.headerKnown = true;
    }
    if (connection.buffer.size() < static_cast<qint64>(connection.required)) return;
    const auto request = LanSync::ParseRequest(connection.buffer.toStdString());  // второй и последний раз
    answerRequest(socket, connection, request);
}
```

**Совместимость.** Протокол не меняется; меняется только стоимость разбора. Поведение при медленном
клиенте сохраняется (ожидание по `readyRead` + таймаут простоя из V-L07).

**Тест.** `LanSyncProtocolTest.cpp`: `incrementalParse` — буфер подаётся по 16 байт, результат совпадает с
разовым разбором; `LanSyncServiceTest`: метрика `parseCalls` (счётчик в тестовой сборке) ≤ 2 на соединение.

**Риск.** Средний: состояние в `Connection` — новое место для ошибки («заголовок разобран, тело пришло не
целиком»); покрыто кейсом «тело приходит в 100 фрагментов».

---

## Сводка

| ID | Волна | Оценка | Зависит от | Основная точка правки |
|---|---|---|---|---|
| V-L01 | W3 | S | — | `LanSyncProtocol.kt:151-158, 250-262`, `LanSyncService.kt:300-304, 384-388` |
| V-L02 | W3 | S | V-L01 | `LanSyncProtocol.cpp:31-42, 118-130, 170-199` (мёртвая ветка `:123-126`) |
| V-L03 | W1 | M | — | `LanSyncService.kt:334-338`, `LanSyncService.cpp:517-537`, `DialogLanSync.cpp:271-282` |
| V-L04 | W1 | M | V-L03 | `BundleImporter.cpp:474-492`, `BundleImporter.h:42`, `mobile/…/BundleImporter.kt:58-69`, 3 ручных пути `current_route_id` |
| V-L05 | W1 | M | V-L03 | `SyncViewModel.kt:108-140`, `SyncScreen.kt` |
| V-L06 | W1 | M | — | `LanSyncAttempts.{h,cpp}`, `LanSyncService.cpp`, `mainwindow_sync.cpp:123-124` |
| V-L07 | W3 | S | — | `LanSyncService.kt:440`, `LanSyncService.cpp:27` |
| V-L08 | W3 | S | — | `LanSyncService.cpp:255-263`, `LanSyncService.kt:188-200` |
| V-L09 | W3 | S | — | `LanSyncService.kt:310-323`, `LanSyncProtocol.kt:89-97`, `LanSyncService.cpp:331-340, 438-448`, `LAN_SYNC.md:68` |
| V-L10 | W3 | S | V-L02 | `LanSyncService.cpp:391-399, 415-418`, `LanSyncService.kt:300-304` |
| V-L11 | W3 | M | V-L02 | `LanSyncService.{h,cpp}:412-420`, `LanSyncProtocol.kt:189-230` |

**Гейт волны W3:** `LanSyncProtocolTest` на обеих сторонах (все кейсы с одинаковыми именами), `LanSyncAttemptsTest`,
`LanSyncBeaconTest`, `LanSyncServiceTest`; фаззинг обеих реализаций (`lan_pc_fuzz.cpp` из отчёта и его
Kotlin-аналог) 10 минут без исключений.
