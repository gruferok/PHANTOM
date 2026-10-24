# Concurrency and Threading — подтвержденные баги

## C-1. Thread thrashing в ProfilesRepo (спаун потока на каждое сохранение)
- **Файлы:** `SOURCE_CODE/pc/src/database/ProfilesRepo.cpp` (строки ~706, ~753)
- **Код:**
  ```cpp
  bool ProfilesRepo::SaveTraffic(const std::shared_ptr<Profile>& profile) {
      ...
      runOnNewThread([=, this] {
          db.exec("UPDATE profiles SET traffic_dl = ?, traffic_up = ? WHERE id = ?", dl, up, id);
      });
      return true;
  }
  void ProfilesRepo::SaveBatch(const QList<std::shared_ptr<Profile>>& profiles) {
      runOnNewThread([=, this] { SaveBatchNow(profiles); });
  }
  ```
- **Проблема:** каждый вызов `SaveTraffic`/`SaveBatch` создаёт новый OS-поток. При частых обновлениях трафика (статистика каждые секунды, батчи профилей) это приводит к thrashing и исчерпанию потоков.
- **Подтверждение:** Confirmed (код).
- **Приоритет:** High

## C-2. Отсутствие мьютекса на уровне соединения SQLite
- **Файлы:** `SOURCE_CODE/pc/include/database/Database.h`, `SOURCE_CODE/pc/src/database/Database.cpp`
- **Проблема:** один `SQLite::Database db` используется репозиториями из UI-потока и фоновых воркеров без внешней сериализации. Хотя SQLite может быть скомпилирован в serialized-режиме, отсутствие явного мьютекса на соединении делает поведение зависимым от сборки и повышает риск `SQLITE_BUSY`/`SQLITE_MISUSE`.
- **Подтверждение:** Confirmed (код: нет `std::mutex`/`QMutex` на `db`).
- **Приоритет:** High

## C-3. Потокобезопасность UI в TestRunner (ResultPoller)
- **Файл:** `SOURCE_CODE/pc/src/ui/mainWindow/TestRunner.cpp` (строки ~188-215, ~255-280)
- **Код:**
  ```cpp
  mw_->dataViewHtmlGenerator_.addTestProgress();
  mw_->UpdateDataView();
  ...
  mw_->UpdateDataView(true);
  ```
  вызываются из фонового потока `ResultPoller` без `runOnUiThread`.
- **Проблема:** обновление виджетов/HTML-генератора из не-GUI потока нарушает модель потоков Qt, риск data race/crash.
- **Подтверждение:** Confirmed (код).
- **Приоритет:** High

## C-4. ResultSink: время жизни и совместный доступ
- **Файл:** `SOURCE_CODE/pc/src/ui/mainWindow/TestRunner.cpp` (класс `ResultSink`)
- **Проблема:** один `ResultSink` разделяется между параллельными пробами и поллерами; при быстрой отмене/сбросе сессии возможны dangling-ссылки в лямбдах.
- **Подтверждение:** Confirmed (риск, код).
- **Приоритет:** Medium

## C-5. BlacklistRepo::AddBatch — db.exec без try/catch
- **Файл:** `SOURCE_CODE/pc/src/database/BlacklistRepo.cpp` (строка ~195: `db.exec(sql);`)
- **Проблема:** исключение из БД propagates наружу; вызывающий код может быть не exception-safe → краш.
- **Подтверждение:** Confirmed (код).
- **Приоритет:** High

## C-6. BlacklistRepo::AddBatch — null-deref outbound
- **Файл:** `SOURCE_CODE/pc/src/database/BlacklistRepo.cpp` (строки ~188-195)
- **Код:**
  ```cpp
  sql += ... + quoted(profile->outbound->name) + "," +
         quoted(profile->outbound->DisplayAddress()) + "," ...
  ```
  при этом `profile->outbound` проверяется на null только для `jsonStr`.
- **Проблема:** если `outbound == nullptr`, произойдёт разыменование null.
- **Подтверждение:** Confirmed (код).
- **Приоритет:** High
