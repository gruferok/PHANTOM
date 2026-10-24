# UI and Lifecycle — подтвержденные баги

## U-1. Потокобезопасность UI из фонового поллера
- **Файл:** `SOURCE_CODE/pc/src/ui/mainWindow/TestRunner.cpp`
- **Проблема:** `ResultPoller` (фоновый поток) вызывает `mw_->dataViewHtmlGenerator_.addTestProgress()` и `mw_->UpdateDataView()` напрямую, без `runOnUiThread`.
- **Подтверждение:** Confirmed (код).
- **Приоритет:** High

## U-2. Неограниченный спаун потоков через runOnNewThread
- **Файл:** `SOURCE_CODE/pc/src/ui/mainWindow/TestRunner.cpp` (ResultPoller конструктор)
- **Проблема:** каждый поллер создаёт новый поток; при массовых тестах — thrashing.
- **Подтверждение:** Confirmed.
- **Приоритет:** Medium

## U-3. Lifetime ResultSink при быстрых отменах
- **Файл:** `SOURCE_CODE/pc/src/ui/mainWindow/TestRunner.cpp` (класс `ResultSink`)
- **Проблема:** общая instance на sweep; при быстром abort/сбросе сессии возможны dangling-ссылки.
- **Подтверждение:** Confirmed (риск).
- **Приоритет:** Medium

## U-4. Geo-ассеты: отсутствие проверки целостности
- **Файлы:** `SOURCE_CODE/pc/src/ui/setting/dialog_basic_settings.cpp` (строки ~504-529), `SOURCE_CODE/pc/src/ui/mainWindow/mainwindow_profile_lifecycle.cpp` (строки ~145-175)
- **Проблема:** `geoip.dat`/`geosite.dat` скачиваются по URL без SHA256-проверки (в отличие от zapret-бинарей).
- **Подтверждение:** Confirmed.
- **Приоритет:** Medium

## U-5. Geo-ассеты: жестко заданные имена файлов
- **Файлы:** `SOURCE_CODE/pc/src/ui/mainWindow/mainwindow_profile_lifecycle.cpp` (строки ~115-116), `SOURCE_CODE/pc/src/ui/setting/dialog_basic_settings.cpp` (строки ~516-529)
- **Проблема:** строгое предположение имён `geoip.dat`/`geosite.dat` независимо от URL/структуры источника.
- **Подтверждение:** Confirmed.
- **Приоритет:** Low
