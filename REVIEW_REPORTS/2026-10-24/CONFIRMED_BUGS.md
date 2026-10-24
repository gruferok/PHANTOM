# Подтверждённые дефекты

Номера строк относятся к коммиту `ae04af3e10f3f9bec4d4b4893584c1e241bd415f`. Формулировки «фактически» ниже относятся либо к приложенному воспроизведению, либо к явно обозначенному статическому пути. Предположения о непроверенных внешних серверах отдельно оговорены.

## REV-01 — `ONLY` для одного PHANTOM захватывает все остальные приложения

**Компонент:** Android per-app VPN. **Оценка:** высокая из-за инверсии области захвата трафика.

### Доказательство

1. `SOURCE_CODE/mobile/app/src/main/kotlin/app/phantom/mobile/ui/route/AppPickerScreen.kt:66-70,134-144` загружает все установленные приложения и не исключает собственный package. Пользователь может выбрать PHANTOM.
2. При `AppsMode.ONLY` и непустом списке `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/gen/ConfigGenerator.kt:161-169` записывает этот список в `include_package`.
3. `SOURCE_CODE/core/server/mobile/phantomcore/tun.go:139-145` передаёт include/exclude-списки в Android-обёртку без дополнительной фильтрации.
4. `SOURCE_CODE/mobile/service/src/main/kotlin/app/phantom/service/AndroidPlatform.kt:79-97` сначала удаляет собственный package из include-списка:
   ```kotlin
   val include = options.includePackage.toList().filter { it != service.packageName }
   ```
   Затем проверяет уже отфильтрованный список. Если он пуст, выполняется ветка `addDisallowedApplication`, а не ветка allow-list.

### Сценарий

1. Открыть профиль маршрутизации → приложения → режим `ONLY`.
2. Выбрать только PHANTOM и сохранить профиль.
3. Запустить VPN.

### Ожидаемое и фактическое поведение

- **Ожидаемое:** конфигурация либо отклоняется как бессмысленная, либо не захватывает сторонние приложения: в исходном allow-list нет ни одного стороннего package.
- **Фактическое:** после фильтрации include становится пустым, а в builder добавляется deny-list только с package самого PHANTOM. По семантике `VpnService.Builder` разрешены все приложения, кроме explicitly disallowed; следовательно, захватываются все сторонние приложения — противоположность исходному выбору.

Это однозначный кодовый путь, но на Android-устройстве в данной среде он не запускался. Отдельный regression test должен проверять исходный, а не только постфильтрационный, характер списка.

## REV-02 — непоместившийся в `Int` порт создаёт правило catch-all

**Компонент:** mobile quick rules и генератор sing-box. **Оценка:** высокая из-за неявного изменения маршрутизации всего трафика.

### Доказательство

- `SOURCE_CODE/mobile/app/src/main/kotlin/app/phantom/mobile/ui/route/QuickRuleForm.kt:75-95` включает кнопку для любого непустого значения. Числовая клавиатура не ограничивает длину и не заменяет проверку диапазона.
- `SOURCE_CODE/mobile/app/src/main/kotlin/app/phantom/mobile/ui/route/RouteViewModel.kt:156-166` создаёт port-rule через:
  ```kotlin
  port = listOfNotNull(value.toIntOrNull())
  ```
  Для числа вне диапазона `Int` результат — пустой список, но само правило всё равно добавляется.
- `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/gen/Rules.kt:71-99` не отклоняет правило без matchers. Пустой `port` просто не сериализуется, после чего остаются только `action` и `outbound`.
- В используемом ядре `SOURCE_CODE/core/third_party/sing-box/route/rule/rule_abstract.go:54-57` `abstractDefaultRule.Match` возвращает `true`, когда `allItems` пуст. То есть полученный JSON действительно является catch-all, а не просто неполным правилом.
- `SOURCE_CODE/mobile/app/src/main/kotlin/app/phantom/mobile/ui/route/RuleEditSheet.kt:77-89` содержит то же отбрасывание нечисловых/переполненных значений через `mapNotNull`, поэтому проблема не ограничена quick form.

### Воспроизведение

В quick rule выбрать тип «порт», destination `direct` и ввести, например, `99999999999999999999`. Production-генератор с полученным после UI-преобразования `RuleSpec` вывел:

```text
port matchers after UI conversion=[]
generated rule keys=[action, outbound]
generated rule={action=route, outbound=direct}
warnings=[]
```

Правило без matchers является catch-all и, будучи первым совпавшим, направляет весь оставшийся трафик по своему destination. Для `direct` это может обойти ожидаемый proxy; для block/reject-подобной настройки аналогичная потеря matcher может затронуть весь трафик.

**Ожидаемое:** сообщение об ошибке и отсутствие нового правила. **Фактическое:** молча создаётся более широкое правило, не содержащее введённого условия.

## REV-03 — сохранение активного профиля не применяется работающим VPN

**Компонент:** mobile route editor/core lifecycle. **Оценка:** средняя.

### Доказательство

- `SOURCE_CODE/mobile/app/src/main/kotlin/app/phantom/mobile/ui/route/RouteEditScreen.kt:74-79` по кнопке Save вызывает только `vm.save()` и показывает сообщение о сохранении.
- `SOURCE_CODE/mobile/app/src/main/kotlin/app/phantom/mobile/ui/route/RouteViewModel.kt:131-139` обновляет БД и rule-set-файлы, но не обращается к `CoreController` и не сравнивает ID с активным профилем.
- Перезапуск при маршрутных изменениях предусмотрен архитектурой: `SOURCE_CODE/mobile/service/src/main/kotlin/app/phantom/service/CoreController.kt:39-47,103-108` прямо требует full restart для routing profile; `RouteActivator.kt:12-16` делает его при **смене** активного ID.
- Текущий маршрут читается при генерации входа для запуска в `SOURCE_CODE/mobile/service/src/main/kotlin/app/phantom/service/PhantomRuntime.kt:134-150`. Работающая `Session` хранит уже сгенерированный `GenerateInput` (`CoreController.kt:62-65,133-151`).
- Поиск по production mobile-коду не нашёл другого наблюдателя за `RouteRepo`, который перезапускал бы core после `routes.update`.

### Сценарий и результат

При запущенном VPN изменить правило в **уже активном** профиле и нажать Save. БД обновляется, но core продолжает работать со старой конфигурацией до отдельного restart/stop-start или иной операции, вызывающей перегенерацию. Повторно нажать «Активировать» для этого профиля нельзя: кнопка активации показывается только для неактивной карточки (`RouteProfilesScreen.kt:134-159`).

**Ожидаемое:** сохранение активного профиля применяется к работающему VPN либо UI явно требует и предлагает перезапуск. **Фактическое:** показано «сохранено», а активная маршрутизация остаётся прежней без предупреждения.

## REV-04 — Xray-мост теряет `spiderX` и TLS `alpn`

**Компонент:** mobile VLESS parser и Xray bridge. **Оценка:** средняя; влияние на конкретный сервер зависит от его настроек.

### Доказательство

- `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/parse/LinkParser.kt:219-232` сохраняет `alpn` в `Tls.alpn` и Reality `spx` в `Tls.spiderX`.
- `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/gen/XrayBridge.kt:103-116` генерирует:
  - `realitySettings` только с `show`, `serverName`, `publicKey`, `shortId`, `fingerprint` — без `spiderX`;
  - `tlsSettings` только с `serverName`, `allowInsecure`, `fingerprint` — без `alpn`.
- Sing-box-генератор рядом сохраняет ALPN (`Outbounds.kt:92-111`), а desktop Xray export сохраняет оба параметра (`pc/src/configs/common/xrayStreamSetting.cpp`, Reality/TLS export). Таким образом, это не общее ограничение модели данных.

### Воспроизведение

Production `LinkParser` разобрал xhttp-Reality ссылку с `spx=%2Fcamouflage&alpn=h2%2Chttp%2F1.1`, после чего production `XrayBridge` построил outbound. Для TLS-повторения ссылка использовалась с `security=tls`.

```text
parsed spiderX=/camouflage
parsed alpn=[h2, http/1.1]
reality keys=[fingerprint, publicKey, serverName, shortId, show]
spiderX in generated reality=false
tls keys=[fingerprint, serverName]
alpn in generated tls=false
```

**Ожидаемое:** непустые явно заданные параметры доходят до Xray. **Фактическое:** они исчезают на границе normalized model → Xray JSON. Это подтверждённая потеря конфигурации; обязательный отказ соединения на внешнем сервере отдельно не проверялся. Сервер, которому нужен конкретный ALPN, может стать недоступным, а нестандартный Reality `spiderX` не будет применён.

## REV-05 — отрицательный `Content-Length` вызывает необработанное исключение на Android

**Компонент:** mobile LAN response parser. **Оценка:** средняя.

### Доказательство и воспроизведение

`SOURCE_CODE/mobile/sub/src/main/kotlin/app/phantom/sub/sync/LanSyncProtocol.kt:250-260` использует `toIntOrNull()`, но не проверяет неотрицательность. Для `-1` проверка truncated body проходит, потому что `available < -1` ложно, после чего отрицательное значение передаётся как длину в `String(...)`.

Production-функция получила:

```text
HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n{}
```

Здесь `\r\n` обозначает фактические CRLF-байты во входной строке. Результат JVM-запуска:

```text
THROWN=java.lang.StringIndexOutOfBoundsException: Range [39, 39 + -1) out of bounds for length 41
```

`SOURCE_CODE/mobile/sub/src/main/kotlin/app/phantom/sub/sync/LanSyncService.kt:372-387` ловит в сетевой операции только `IOException`; `StringIndexOutOfBoundsException` не превращается в обычную ошибку связи.

**Ожидаемое:** `LanSyncResponse(ok=false, error="malformed content length")`. **Фактическое:** unchecked exception выходит из parser и сетевого обработчика.

## REV-06 — desktop принимает malformed `Content-Length` как нормальный ответ

**Компонент:** PC LAN response parser. **Оценка:** средняя.

### Доказательство

- Внутренний `contentLength` в `SOURCE_CODE/pc/src/sync/LanSyncProtocol.cpp:24-40` возвращает `-1` при отсутствии заголовка и `-2` при нечисловом или превышающем `kMaxBodyBytes` значении.
- `ParseRequest` корректно различает `-2` (`LanSyncProtocol.cpp:118-126`).
- `ParseResponse` на строках `188-197` этого различия не делает: **любое** отрицательное значение используется как `std::string::npos`, после чего выставляется `response.ok = true`.

### Воспроизведение

Production `LanSyncProtocol.cpp` был скомпилирован с harness, вызывающим `ParseResponse` для одного и того же тела `{}` и разных заголовков:

```text
abc: ok=1 error='' body='{}'
-1: ok=1 error='' body='{}'
999999999: ok=1 error='' body='{}'
```

`abc` и `-1` malformed; `999999999` также превышает протокольный лимит 16 MiB. Все три ответа признаны успешно разобранными.

**Ожидаемое:** ошибка malformed/oversized content length. **Фактическое:** malformed framing эквивалентен отсутствующему `Content-Length`, а тело до конца соединения передаётся следующему обработчику. Существующий `LanSyncProtocolTest` эти случаи не покрывает.

## REV-07 — Android отвечает `200 OK`, даже когда входящий пакет не применён

**Компонент:** mobile LAN server и PC/mobile sender. **Оценка:** средняя из-за ложного подтверждения синхронизации.

### Доказательство

- `SOURCE_CODE/mobile/app/src/main/kotlin/app/phantom/mobile/ui/sync/SyncViewModel.kt:111-127` сообщает об ошибке разбора/применения **возвращённой строкой**: `Пакет не разобран…` или `Пакет не применён…`. Тип результата не содержит признака успеха.
- `SOURCE_CODE/mobile/sub/src/main/kotlin/app/phantom/sub/sync/LanSyncService.kt:318-337` игнорирует смысл этой строки и после любого невыброшенного результата `bundleReceiver` отправляет `buildResponse(200, "{\"ok\":true}")`.
- PC в `SOURCE_CODE/pc/src/sync/LanSyncService.cpp:523-537` считает любой HTTP 200 на push успешным и показывает `Sent.`. Mobile sender аналогично проверяет только статус (`mobile/sub/.../LanSyncService.kt:382-406`).

### Воспроизведение

В JVM-harness использовались production `LanSyncService` и `LanSyncProtocol`; заглушка касалась только discovery beacon. Callback входящего пакета вернул фактическую ошибку `Пакет не применён: malformed`. На реальном TCP-запросе `POST /v1/bundle` получено:

```text
receiver result=Пакет не применён: malformed (not-json)
wire status line=HTTP/1.1 200 OK
wire body={"ok":true}
```

**Ожидаемое:** неуспешный статус/тело, чтобы отправитель показал ошибку и не считал данные синхронизированными. **Фактическое:** ошибка видна только в локальном журнале получателя; удалённый отправитель получает успешное подтверждение.

## REV-08 — Gradle wrapper не имеет executable bit

**Компонент:** mobile build entry point. **Оценка:** низкая, с обходным путём.

### Доказательство

```text
$ git ls-files -s SOURCE_CODE/mobile/gradlew
100644 23d15a9367071145e9c79bb4ddf879d1fbe78b5d 0  SOURCE_CODE/mobile/gradlew

$ stat -c '%A %a %n' SOURCE_CODE/mobile/gradlew
-rw-r--r-- 644 SOURCE_CODE/mobile/gradlew

$ ./gradlew --version
Permission denied
```

Штатный способ запуска Unix wrapper не работает на Linux без предварительного `chmod` или вызова через `bash`. Проверка через `bash ./gradlew --version` дошла до попытки скачать дистрибутив, то есть обход действительно запускает script; последующий SSL handshake failure относится к сетевой среде и не входит в этот дефект.
