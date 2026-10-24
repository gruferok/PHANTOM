# Опровергнутые утверждения из старых аудит-отчётов

Эти утверждения из `KNOWLEDGE_AND_MEMORY/AUDIT_REPORTS/` не подтверждаются текущим кодом.

## R-1. Reader counter leak (`openReaders`)
- **Отчёт:** `concurrency.md` #2
- **Проверка:** `query0` инкрементирует `openReaders` после `new Statement`, затем оборачивает в `StatementPtr` (RAII). При исключении в `bindArgs` unique_ptr уничтожается и `StatementReleaser` декрементирует счётчик. Утечки нет.
- **Вердикт:** Refuted.

## R-2. Deadlock в `on_menu_remove_invalid_triggered` (recursive QMutex)
- **Отчёт:** `ui.md`
- **Проверка:** текущий код использует `QMutex access` + `QSemaphore done`, без рекурсивного локинга одного мьютекса.
- **Вердикт:** Refuted (исправлено).

## R-3. VmessParser: фрагмент ломает base64
- **Отчёт:** `mobile/link_parsers.md` #2
- **Проверка:** `VmessParser.parse` делает `substringBefore('#')` перед декодированием.
- **Вердикт:** Refuted (исправлено).

## R-4. Port range validation отсутствует в LinkParser
- **Отчёт:** `mobile/link_parsers.md` #4
- **Проверка:** `value.toIntOrNull()?.takeIf { it in 1..65535 }`.
- **Вердикт:** Refuted.

## R-5. Port range validation отсутствует в ConfigGenerator
- **Отчёт:** `mobile/config_generator.md` #1
- **Проверка:** парсеры валидируют порты; генератор доверяет входу (см. MP-1).
- **Вердикт:** Partially refuted (генератор не валидирует, но парсеры валидируют).

## R-6. failed() не останавливает выполнение
- **Отчёт:** `configs.md`
- **Проверка:** каждое место вызова делает `if (failed()) return ctx.result;`.
- **Вердикт:** Refuted.

## R-7. `--new` separator skip (уточнение)
- **Отчёт:** `configs.md`
- **Проверка:** подтверждается только при пустом tcpPorts (см. K-4).
- **Вердикт:** Confirmed (см. K-4).
