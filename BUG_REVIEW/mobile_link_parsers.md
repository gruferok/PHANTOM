# Mobile Link Parsers — подтвержденные баги/риски

## M-1. percentDecode: замена `+` на `%2B`
- **Файл:** `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/parse/LinkParser.kt` (строка ~192)
- **Код:**
  ```kotlin
  internal fun percentDecode(s: String): String =
      try { java.net.URLDecoder.decode(s.replace("+", "%2B"), "UTF-8") }
      catch (e: Exception) { s }
  ```
- **Проблема:** все `+` заменяются на `%2B`, поэтому стандартное кодирование пробела (`+`) в query-параметрах не декодируется.
- **Подтверждение:** Confirmed (код).
- **Приоритет:** Medium

## M-2. Shadowsocks SIP002: тихий null при плохом base64
- **Файлы:** `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/parse/*.kt`
- **Проблема:** некорректный base64 в legacy SIP002 возвращает null без диагностического исключения.
- **Подтверждение:** Confirmed (отчёт).
- **Приоритет:** Low

## M-3. Port range validation в VmessParser alterId
- **Файл:** `SOURCE_CODE/mobile/config/src/main/kotlin/app/phantom/config/parse/VmessParser.kt` (строка ~46)
- **Проблема:** `alterId` парсится через `toIntOrNull()` без проверки диапазона (не критично, но нет валидации).
- **Подтверждение:** Confirmed (minor).
- **Приоритет:** Low
