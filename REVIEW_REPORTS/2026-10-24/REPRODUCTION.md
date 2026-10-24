# Воспроизведения и запущенные проверки

Все временные harness-файлы создавались вне репозитория. В git добавляется только эта документация. Production-файлы не патчились и не подменялись; там, где для изолированной JVM-компиляции понадобились stubs, их назначение указано отдельно.

## 1. Матрица подтверждений

| Проверка | Production-код | Заменённые внешние зависимости | Результат |
|---|---|---|---|
| Mobile negative `Content-Length` | `sub/sync/LanSyncProtocol.kt` | Нет | Воспроизведён `StringIndexOutOfBoundsException` |
| PC malformed `Content-Length` | `pc/src/sync/LanSyncProtocol.cpp` | Нет | `abc`, `-1`, `999999999` приняты с `ok=1` |
| Xray field propagation | `LinkParser.kt`, все parser dependencies, `VlessParser.kt`, `ServerSpec.kt`, `XrayBridge.kt` | Минимальный JSON object builder вместо kotlinx.serialization | В normalized model поля есть, в output keys их нет |
| Port-rule generation | `ServerSpec.kt`, `RouteSpec.kt`, `Rules.kt` | Минимальный JSON object builder вместо kotlinx.serialization | Получен объект только с `action` и `outbound`, warnings пуст |
| LAN false success | `LanSyncService.kt`, `LanSyncProtocol.kt` | Только discovery beacon (`LanSyncBeacon(s)`) | Реальный TCP response `200 OK` при возвращённой callback-ом ошибке |
| Mobile wrapper | Фактический `gradlew` и git index | Нет | `100644`, `Permission denied` |

JSON-stubs в проверках Xray/port реализуют только используемые контейнеры и builder-функции. Они не выбирают ключи за production-код: состав ключей по-прежнему целиком определяется `XrayBridge.kt`/`Rules.kt`. Эти проверки не заменяют полный Gradle build и не проверяют сериализацию библиотеки kotlinx.

## 2. Mobile: отрицательная длина ответа

Минимальный вызов production parser:

```kotlin
import app.phantom.sub.sync.LanSyncProtocol

fun main() {
    val raw = "HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n{}"
    try {
        println(LanSyncProtocol.parseResponse(raw))
    } catch (t: Throwable) {
        println("THROWN=${t::class.qualifiedName}: ${t.message}")
    }
}
```

Фактический вывод:

```text
THROWN=java.lang.StringIndexOutOfBoundsException: Range [39, 39 + -1) out of bounds for length 41
```

Ожидаемый regression case: parser возвращает `LanSyncResponse` с `ok=false` и не бросает исключение для отрицательных, нечисловых и превышающих лимит значений.

## 3. PC: malformed длина ответа

Использованный C++-harness:

```cpp
#include "include/sync/LanSyncProtocol.h"
#include <iostream>

int main() {
    for (const char* length : {"abc", "-1", "999999999"}) {
        const std::string raw = std::string("HTTP/1.1 200 OK\r\nContent-Length: ")
            + length + "\r\n\r\n{}";
        const auto response = LanSync::ParseResponse(raw);
        std::cout << length << ": ok=" << response.ok
                  << " error='" << response.error << "' body='" << response.body << "'\n";
    }
}
```

Компиляция выполнялась с настоящим `SOURCE_CODE/pc/src/sync/LanSyncProtocol.cpp`, стандартом C++20. Фактический вывод:

```text
abc: ok=1 error='' body='{}'
-1: ok=1 error='' body='{}'
999999999: ok=1 error='' body='{}'
```

## 4. Mobile: потеря Xray-параметров

Основной вход:

```text
vless://00000000-0000-0000-0000-000000000001@example.com:443?security=reality&type=xhttp&path=%2Fsocket&spx=%2Fcamouflage&alpn=h2%2Chttp%2F1.1&sni=cdn.example&pbk=key&sid=ab&fp=chrome#repro
```

Перед вторым вызовом `security=reality` заменялся на `security=tls`. Harness проверял, что parser действительно сохранил входные поля, затем читал ключи production-generated `streamSettings`.

```text
parsed spiderX=/camouflage
parsed alpn=[h2, http/1.1]
reality keys=[fingerprint, publicKey, serverName, shortId, show]
spiderX in generated reality=false
tls keys=[fingerprint, serverName]
alpn in generated tls=false
```

Это воспроизведение потери данных при генерации, не сетевой тест с Xray-сервером.

## 5. Mobile: port-rule без matcher

В quick rule используется числовое значение `99999999999999999999`. Оно подходит под числовую клавиатуру, но `toIntOrNull()` возвращает `null`. Harness повторил точное преобразование из `RouteViewModel.buildRule`, затем вызвал настоящий `Rules.build`:

```kotlin
val rule = RuleSpec(
    name = entered,
    port = listOfNotNull(entered.toIntOrNull()),
    outbound = "direct",
)
val result = Rules.build(RouteSpec(listOf(rule)), emptyMap(), emptyMap(), mutableListOf())
```

Фактический вывод:

```text
port matchers after UI conversion=[]
generated rule keys=[action, outbound]
generated rule={action=route, outbound=direct}
warnings=[]
```

## 6. LAN: ошибка применения подтверждается успехом

Harness поднял production `LanSyncService` на ephemeral TCP-порту, открыл pairing window и отправил сырой `POST /v1/bundle` с телом `not-json`. `bundleReceiver` вернул `Пакет не применён: malformed (...)` — тот же способ сообщения об ошибке, который использует `SyncViewModel.receiveBundle`.

```text
receiver result=Пакет не применён: malformed (not-json)
wire status line=HTTP/1.1 200 OK
wire body={"ok":true}
```

Discovery был заменён заглушкой, чтобы изолированно скомпилировать service без kotlinx-generated beacon serializer. TCP server, request parser, authorization check, вызов receiver и response builder были production-кодом.

## 7. Существующие тесты, которые действительно прошли

Plain-C++ тесты собирались `g++ -std=c++20 -Wall -Wextra -Werror` с их production dependencies и запускались:

| Тест | Результат |
|---|---|
| `SOURCE_CODE/pc/tests/ChainPickerTest.cpp` | `all checks passed` |
| `SOURCE_CODE/pc/tests/SpeedFloorPlanTest.cpp` | `all checks passed` |
| `SOURCE_CODE/pc/tests/LanSyncProtocolTest.cpp` | `all checks passed` |

Прохождение `LanSyncProtocolTest` не опровергает REV-06: в нём нет воспроизведённых malformed/negative/oversized response cases.

## 8. Проверки, которые не удалось выполнить в этой среде

- Полный Android/Gradle build не запускался. Прямой `./gradlew` остановлен REV-08; запуск через `bash ./gradlew --version` не смог скачать Gradle 8.14.3 из-за SSL handshake EOF. Это ограничение среды, а не тестовый failure.
- Go-тесты не дошли до выполнения кода: разрешение внешних модулей закончилось ошибками доступа/ревизий зависимостей. Нельзя считать это ни прохождением, ни падением самих тестов.
- Полный Qt/CMake build не запускался: CMake в среде отсутствует. Выполнялись только независимые C++-тесты и harness.
- Android device/emulator и внешний Xray-сервер не использовались.

Изолированный Kotlin harness использовал Kotlin 2.4.21 и JDK 25; проект декларирует Kotlin 2.2.20 и JVM toolchain 21. Поэтому результаты используются только для воспроизведения конкретной логики production-файлов, а не как утверждение о совместимости полной сборки.
