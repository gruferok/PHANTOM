# PHANTOM Mobile: правила для агентов

Спецификация: docs/superpowers/specs/2026-09-23-phantom-mobile-design.md
План: docs/superpowers/plans/2026-09-23-phantom-mobile.md

## Нельзя
- коммитить в main и трогать C:\WORKS\PHANTOM (рабочее дерево пользователя); работать в C:\WORKS\PHANTOM-wt\mobile, ветка mobile;
- трогать build-* папки и запущенный PHANTOM.exe; живую базу throne.db — только копией в scratch;
- `go test` в core/server (корень, package main) без проверки DNS адаптеров (docs/PHANTOM-guide-for-agents.md, раздел 12);
- импортировать internal/boxdns в core/server/mobile;
- модели субагентов выше opus; модель всегда указывать явно;
- класть в лог cookie, SAPISID, Authorization, URL подписок с query.

## Сборка
- ядро: `powershell -File core\server\mobile\phantomcore\build.ps1` → mobile\app\libs\phantomcore.aar (в сборку его отдаёт модуль `:core`, остальные зависят от `:core`)
- JVM-тесты: `mobile\gradlew.bat test`
- APK: `mobile\gradlew.bat :app:assembleDebug`
- инструментальный тест VPN: `mobile\gradlew.bat :service:connectedDebugAndroidTest` (эмулятор запущен); согласие на VPN тест выдаёт себе сам (`appops set <пакет> ACTIVATE_VPN allow`); для приложения вручную: `adb shell appops set app.phantom.mobile ACTIVATE_VPN allow`
- VPN по ссылке без UI (только debug-сборка): `adb shell "am start -n app.phantom.mobile/.debug.DebugConnectActivity --es link '<vless://…>'"`; стоп: `adb shell am start -n app.phantom.mobile/.debug.DebugConnectActivity --ez stop true`
- эмулятор: `%LOCALAPPDATA%\Android\Sdk\emulator\emulator.exe -avd <имя>`; adb: `%LOCALAPPDATA%\Android\Sdk\platform-tools\adb.exe`
- телефон пользователя (Lenovo L71091, Android 12) подключает сам пользователь; спрашивать перед установкой.

## Фикстуры
- ссылки серверов: mobile/config/src/test/resources/links/ — обезличены (uuid 00000000-…, ключи reality тестовые, адреса example.com);
- пакет импорта: docs/mobile/fixtures/bundle-v1.json.
