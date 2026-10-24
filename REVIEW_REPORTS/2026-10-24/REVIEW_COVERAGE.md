# Охват ревью, ограничения и отклонённые гипотезы

## 1. Как проводилось ревью

Состояние на начало и конец работы контролировалось через `git status`; исходное дерево было чистым. Ветка и базовый коммит не менялись. Старые записи в `KNOWLEDGE_AND_MEMORY/AUDIT_REPORTS` использовались только как указатели для новой проверки: метка `Confirmed` в старом документе сама по себе доказательством не считалась.

Ревью сочетало:

1. инвентаризацию всех модулей и test entry points;
2. чтение first-party кода на критических путях конфигурации, маршрутизации, синхронизации и жизненного цикла core;
3. сопоставление PC/mobile/core реализаций одного контракта;
4. проверку старых гипотез против текущего кода;
5. изолированные воспроизведения с настоящими production-файлами;
6. запуск доступных существующих тестов без изменения проекта.

## 2. Охват по частям репозитория

### PC (`SOURCE_CODE/pc`)

Инвентаризированы C++20/Qt6-код, bundled dependencies и пять test-файлов. Углублённо просматривались:

- export/import normalized configs, TLS/Reality/transport и identity;
- генерация конфигурации, chain picker, speed-floor planning;
- database entities/repositories и основные lifecycle-пути;
- testing pipeline и markers;
- route/profile UI и вызовы применения настроек;
- LAN discovery/framing/client/server и bundle integration;
- независимые от Qt тестовые компоненты.

Запущены три plain-C++ test suite. `GroupTest` и `ProfileTestMarkerTest`, а также полный Qt build, в этой среде не выполнялись.

### Mobile (`SOURCE_CODE/mobile`)

Инвентаризированы все Gradle-модули и JVM/Android tests. Просматривались:

- parsers всех поддерживаемых share-link schemes, normalized model, sing-box/Xray generators и golden fixtures;
- route editor, quick rules, app picker, activation и настройки;
- `CoreController`, runtime, VPN service, Android platform adapter и per-app capture;
- subscription fetch/update/merge, bundle import/export и LAN sync;
- Room entities/DAOs/repositories/migration и SettingsStore;
- checks, markers, selector/auto runtime и probe wiring;
- manifests, wrapper, version catalog и build configuration.

Часть логики подтверждена JVM-harness-ами; instrumented Android tests и полный Gradle test suite не запускались по причинам из [REPRODUCTION.md](REPRODUCTION.md#8-проверки-которые-не-удалось-выполнить-в-этой-среде).

### Core (`SOURCE_CODE/core`)

Просматривались first-party Go server/mobile integration, включая:

- IPC dispatch и peer/parent checks;
- start/stop/swap/probe/stats paths;
- mobile platform/tun/DNS/log bridges;
- передачу include/exclude package lists;
- Xray readiness/lifecycle и outbound registry;
- независимые slot/browser-CDP участки и их тесты как источник ожидаемого поведения.

Vendored `third_party/sing-box` учитывался на integration boundaries. Это не был отдельный полный security audit всего upstream fork и всех bundled C/C++ dependencies; такое утверждение из данного отчёта делать нельзя.

### Документация и исторические материалы

Прочитаны архитектурные памятки, bundle/LAN/mobile-документация, старые audit reports и bugfix case studies. Расхождения с текущим кодом не переносились в список дефектов без новой проверки.

## 3. Гипотезы, не включённые в findings

### Сокращённый mobile `IdentityKey`

Не подтверждено как дефект. Desktop также намеренно исключает часть transport/TLS-полей из export identity. Кроме того, `ProbeOutbound.key` не сериализуется в реальный core JSON: `AarCoreApi.probeJson` передаёт только `outbound`, `xray` и `detour`. Поэтому предположение о новом классе runtime-коллизий было бы необоснованным.

### Старый cross-thread mutex unlock при удалении профилей

Не является актуальным finding. Текущий `on_menu_remove_invalid_triggered` использует snapshot `profileIDs` и `QSemaphore`; старая схема из исторического аудита в этом коде отсутствует.

### Старые замечания о share-link портах и VMess fragment

Текущий parser уже содержит соответствующие проверки/исправления. Старые описания не были скопированы в отчёт.

### Потеря соединения из-за `spiderX`/ALPN на конкретном сервере

Подтверждена только потеря полей в JSON (REV-04). Без реального сервера нельзя утверждать, что каждая такая конфигурация обязательно перестанет соединяться; это условное влияние, а не отдельный воспроизведённый bug.

### Иные статические подозрения

Потенциальные edge cases, для которых не был замкнут production path или не установлен пользовательский эффект, сознательно не включены. Отчёт не использует количество подозрений как показатель полноты ревью.

## 4. Ограничения среды

- Нет полного Gradle distribution/Android SDK run; скачивание wrapper distribution завершилось SSL handshake EOF.
- Нет CMake; Qt6 application не собирался.
- Go toolchain был получен временно, но внешние module dependencies не разрешились; focused Go tests не выполнялись.
- Kotlin/JDK harness использовал временные toolchain-файлы вне git. Версии отличаются от проектных, что учтено в границах выводов.
- Нет Android device/emulator и живых VPN/Xray endpoints.

Эти ограничения не превращают незапущенные suites в пройденные и не используются для объявления сетевых/toolchain failures багами проекта.

## 5. Пробелы regression coverage, видимые из findings

Если команде понадобится закрыть находки тестами после отдельного решения об исправлениях, минимально значимые случаи:

1. `ONLY` с собственным package, `ONLY` только с неустановленными package и смешанный список — проверка фактического allow/deny режима builder.
2. Порт: нечисловое значение, `0`, `65536`, переполнение `Int`, валидные `1` и `65535`; правило без matchers не должно возникать случайно.
3. Save активного и неактивного профиля при Running/Stopped: ожидаемый restart должен быть явным.
4. Parser → Xray JSON round trip с непустыми `spx` и `alpn`, а не только fixture без этих полей.
5. Единая матрица PC/mobile response framing: absent, valid, nonnumeric, negative, overflow, above-limit и truncated `Content-Length`.
6. LAN receiver result success/failure: HTTP status и видимый отправителю outcome должны согласовываться с фактическим применением пакета.
7. Проверка executable mode `gradlew` в CI на Unix checkout.

Это рекомендации по проверке, не внесённые изменения и не скрытые патчи.
