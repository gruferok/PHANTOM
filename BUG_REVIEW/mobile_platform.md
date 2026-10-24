# Mobile Platform & Config Generator — подтвержденные риски

## MP-1. Fallback-порты без range validation (ConfigGenerator)
- **Файлы:** `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/gen/*.kt`
- **Проблема:** `port = parsed.port ?: 443` и подобные fallback'и не валидируют диапазон 1..65535 (в самих парсерах валидация есть, но генератор доверяет входу).
- **Подтверждение:** Partially confirmed (генератор не валидирует).
- **Приоритет:** Low

## MP-2. Foreground Service lifecycle (Android 14+)
- **Файлы:** `SOURCE_CODE/mobile/service/src/main/kotlin/app/phantom/service/`
- **Проблема:** управление fd и foreground service type должно строго соответствовать лимитам Android 14+; риск `ForegroundServiceStartNotAllowedException`.
- **Подтверждение:** Risk (требует рантайм-проверки).
- **Приоритет:** Medium

## MP-3. NoSuchMethodError риск в чистых JVM-модулях
- **Файлы:** `SOURCE_CODE/mobile/config/...`, `coreapi`, `checks`, `auto`
- **Проблема:** чистые JVM-модули не проходят Android Lint; вызовы API, появившиеся после minSdk, могут упасть на старых Android.
- **Подтверждение:** Исторически подтверждено (кейс 2), текущий код использует строковые перегрузки.
- **Приоритет:** Medium (регрессионный риск)
