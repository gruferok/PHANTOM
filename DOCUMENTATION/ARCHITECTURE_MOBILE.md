# Архитектура PHANTOM Mobile (Android)

Документ описывает внутреннее устройство, модульную структуру и платформенные особенности Android-версии PHANTOM.

---

## 1. Общий обзор системы

PHANTOM Mobile — полнофункциональный VPN-клиент для Android (API 26+ / Android 8.0–15), построенный на современном стеке **Kotlin + Jetpack Compose** и нативном ядре **Go (sing-box + Xray)**, скомпилированном в библиотеку `phantomcore.aar`.

```
+-------------------------------------------------------------+
|               PHANTOM Mobile UI (:app module)               |
|  - Jetpack Compose, Material 3, Navigation                  |
|  - ViewModel, StateFlow, Coroutines                         |
+------------------------------+------------------------------+
                               |
+------------------------------v------------------------------+
|             Сервисный слой (:service, :data)                |
|  - Android VpnService (tun0 интерфейс)                     |
|  - Foreground Service (Android 14+ compatible)              |
|  - Room Database (SQLite, Entities, TypeConverters)         |
|  - LocalResolver (DnsResolver.rawQuery, API 29+)            |
+------------------------------+------------------------------+
                               | gomobile JNI
+------------------------------v------------------------------+
|                Нативное ядро (phantomcore.aar)              |
|  - sing-box v1.13 mobile runtime                           |
|  - Xray-core cgo runtime                                    |
|  - Route & DNS dispatcher, Rule-set manager                 |
+-------------------------------------------------------------+
```

---

## 2. Модульная структура проекта (Gradle)

Проект разделен на 9 независимых модулей для чистой изоляции зон ответственности:

1. **`:app`**
   - Графический интерфейс на Jetpack Compose.
   - Экраны: Главный (подключение, статус), Серверы, Маршрутизация, Подписки, Проверки, Настройки, Импорт/Экспорт бандла.
   - `DebugConnectActivity`: прямая активация VPN по ссылке из консоли без UI.

2. **`:service`**
   - `PhantomVpnService`: реализация Android `VpnService`. Создает виртуальный интерфейс `tun0`, конфигурирует MTU, IP-адреса и маршруты.
   - `AndroidPlatform`: реализация платформенного моста для ядра Go (защита сокетов `protect()`, получение сетевых интерфейсов, системный резолвинг DNS).

3. **`:core`**
   - Инкапсулирует `app/libs/phantomcore.aar`.
   - Предоставляет Kotlin-обертки для вызова нативных методов ядра `Start()`, `Stop()`, `QueryStats()`.

4. **`:coreapi`**
   - Чистые интерфейсы и модели данных ядра, отвязанные от конкретной реализации (чистый Kotlin, без Android SDK зависимостей).

5. **`:config`**
   - `LinkParser`: разбор URI протоколов (VLESS, Trojan, Hysteria2, TUIC, Shadowsocks, VMess).
   - `ConfigGenerator`: генерация и валидация JSON-дерева настроек для sing-box и Xray.

6. **`:data`**
   - Локальная база данных на **Android Room**:
     - `ServerEntity`, `SubscriptionEntity`, `RouteProfileEntity`, `ServiceCheckEntity`, `IdentityEntity`.
   - DAO, транзакции, миграции схемы.

7. **`:sub`**
   - Фоновое обновление подписок по расписанию через `WorkManager`.
   - Поддержка форматов base64, SIP002, SIP008, Clash YAML.
   - Подстановка кастомных личностей (User-Agent, HWID, заголовки).

8. **`:checks`**
   - Сервисный движок тестирования серверов (ICMP, TCP Handshake, HTTP 204, кастомные проверки доступности API).

9. **`:auto`**
   - Логика автоматического выбора оптимального сервера (AutoMode v2).

---

## 3. Критические платформенные решения

### 3.1. Резолвинг DNS без `/etc/resolv.conf` (LocalResolver)
- **Проблема:** ядро sing-box в режиме `local` DNS пытается читать Linux-файл `/etc/resolv.conf`, которого не существует в песочнице Android, после чего запрашивает локальный хост `[::1]:53`, приводя к полной потере сети.
- **Решение:** системный резолвер перенесен в Kotlin-слой (`LocalResolver`). Начиная с Android 10 (API 29), запросы выполняются через асинхронный системный вызов `android.net.DnsResolver.rawQuery`. Полученные ответы транслируются обратно в ядро Go через `SetLocalDNSTransport`.

### 3.2. Обход бага `sagernet/netlink` и fdsan
- **Проблема:** библиотека `sagernet/netlink` при сбое `bind()` (запрещен на Android 11+ через SELinux `avc: denied` для `NETLINK_ROUTE`) закрывала сокет через `unix.Close`, но оставляла объект `os.File`. Финализатор GC закрывал тот же файловый дескриптор повторно через некоторое время, когда этот fd уже принадлежал другому ресурсу (дисплейному буферу, Binder или сокету туннеля), приводя к сбою `fdsan` или застреванию трафика на 0 Б/с.
- **Решение:** использование стаба `network_environment_stub.go` для Android и получение маршрутов по умолчанию напрямую из `AndroidPlatform.getInterfaces`.

### 3.3. Совместимость с Android 12 (API 32)
- **Проблема:** перегрузка `URLDecoder.decode(String, Charset)` появилась только в API 33 (Android 13). Вызов этой перегрузки в чистых JVM-модулях приводил к фатальному `NoSuchMethodError` на Android 12 и крашу импорта ссылок.
- **Решение:** замена на обратно совместимый вызов `URLDecoder.decode(String, "UTF-8")`.

---

## 4. Сборка ядра и приложения

```bash
# 1. Сборка нативного ядра (генерирует phantomcore.aar)
powershell.exe -File core/server/mobile/phantomcore/build.ps1

# 2. Запуск JVM-тестов
./gradlew test

# 3. Сборка релизного APK
./gradlew :app:assembleRelease
```
