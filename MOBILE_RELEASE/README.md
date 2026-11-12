# PHANTOM Mobile - Бинарные релизы (APK)

В этой папке находятся готовые к установке установочные пакеты Android (APK) PHANTOM Mobile.

## Содержимое

1. **`PHANTOM-1.0.5-arm64.apk`** (Рекомендуется для большинства современных телефонов)
   - Архитектура: ARM64 (arm64-v8a)
   - Версия: 1.0.5
   - Включает все критические исправления:
     - Обход бага `sagernet/netlink` на Android 11+ (предотвращает зависания передачи туннеля и сбои fdsan).
     - Системный DNS-резолвер `LocalResolver` через `DnsResolver.rawQuery` (работает без `/etc/resolv.conf`).
     - Совместимость с Android 12 (API 32) и ниже (`URLDecoder.decode(String, "UTF-8")`).
     - Пинг, проверка скорости и доступности сервисов по всему списку серверов.
     - Безопасный импорт бандлов без сбоев SQLite UNIQUE constraint.

2. **`PHANTOM-1.0-universal.apk`**
   - Универсальная сборка, содержащая нативные библиотеки для всех поддерживаемых платформ: `arm64-v8a`, `armeabi-v7a`, `x86_64`.
   - Подходит для эмуляторов x86_64 и устаревших 32-битных ARM устройств.

## Требования

- **ОС:** Android 8.0 (API 26) или новее. Рекомендуется Android 10+ (API 29+).
- **Разрешения:**
  - Разрешение на установку VPN-соединения (`VpnService`).
  - Уведомления (для Foreground Service на Android 13+).
  - Фоновая работа без ограничений батареи (для стабильной работы туннеля в фоне).

## Установка через ADB

```bash
# Установка на подключенное устройство
adb install -r PHANTOM-1.0.5-arm64.apk

# Выдача разрешения на активацию VPN (для автоматического тестирования без всплывающего системного диалога)
adb shell appops set app.phantom.mobile ACTIVATE_VPN allow
```

## Тестирование подключения по ссылке из терминала (Debug)

```bash
# Старт туннеля по VLESS/Shadowsocks ссылке:
adb shell "am start -n app.phantom.mobile/.debug.DebugConnectActivity --es link '<ваша_ссылка>'"

# Остановка туннеля:
adb shell am start -n app.phantom.mobile/.debug.DebugConnectActivity --ez stop true
```
