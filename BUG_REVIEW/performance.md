# Performance and Architecture — подтвержденные баги

## P-1. WAL checkpoint TRUNCATE starvation под нагрузкой чтения
- **Файл:** `SOURCE_CODE/pc/src/database/Database.cpp` (строки ~102-122)
- **Проблема:** `PRAGMA wal_checkpoint(TRUNCATE)` требует `openReaders == 0`. При непрерывных фоновых чтениях (UI/статистика) чекпоинт откладывается, WAL-файл растёт неограниченно.
- **Подтверждение:** Confirmed (код + MEMORY_AND_NUANCES).
- **Приоритет:** High

## P-2. Блокирующий VACUUM
- **Файл:** `SOURCE_CODE/pc/src/database/Database.cpp` (строка ~143)
- **Проблема:** `VACUUM` блокирует БД эксклюзивно; даже в фоновом потоке может вызвать `SQLITE_BUSY` и фризы.
- **Подтверждение:** Confirmed.
- **Приоритет:** High

## P-3. Частая JSON-сериализация членств групп
- **Файлы:** `SOURCE_CODE/pc/src/database/GroupsRepo.cpp`, `ProfilesRepo.cpp`
- **Проблема:** членства хранятся/обновляются как JSON-массивы строк (`profiles_json`), что создаёт write amplification и CPU-overhead.
- **Подтверждение:** Confirmed.
- **Приоритет:** Medium

## P-4. directDomainsRuleSetPath зависит от QDir::currentPath()
- **Файл:** `SOURCE_CODE/pc/src/configs/generate.cpp` (строка ~408)
- **Код:**
  ```cpp
  QString directDomainsRuleSetPath() {
      return QDir(QDir::currentPath()).absoluteFilePath("phantom-direct-domains.json");
  }
  ```
- **Проблема:** генерация конфига зависит от текущей рабочей директории; при её изменении файл не находится.
- **Подтверждение:** Confirmed (код).
- **Приоритет:** Medium

## P-5. ExcludedAddresses: синхронный DNS в UI-потоке
- **Файл:** `SOURCE_CODE/pc/src/configs/zapret/ZapretManager.cpp`
- **Проблема:** `QHostInfo::fromName(server)` выполняется синхронно; при вызове из UI-потока возможны фризы.
- **Подтверждение:** Confirmed (отчёт configs).
- **Приоритет:** Medium
