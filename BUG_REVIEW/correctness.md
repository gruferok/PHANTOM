# Correctness, Transactions, Error Handling — подтвержденные баги

## K-1. Подавление ошибок в batch-операциях Database
- **Файл:** `SOURCE_CODE/pc/include/database/Database.h` (метод `exec`), `SOURCE_CODE/pc/src/database/Database.cpp`
- **Код:**
  ```cpp
  template<typename... Args>
  void exec(const std::string& sql, Args&&... args) {
      try { exec0(...); }
      catch (std::exception& e) { NotifyError(sql, e); }
  }
  ```
- **Проблема:** исключение перехватывается и не rethrow-ится; вызывающий код не может узнать об ошибке записи.
- **Подтверждение:** Confirmed.
- **Приоритет:** High

## K-2. Отсутствие кросс-репозиторных транзакций
- **Файлы:** `SOURCE_CODE/pc/src/database/ProfilesRepo.cpp`, `SOURCE_CODE/pc/src/database/GroupsRepo.cpp`
- **Проблема:** операции, затрагивающие несколько таблиц (профиль + членство в группе), выполняются отдельными нетранзакционными statement'ами; сбой посередине оставляет БД в неконсистентном состоянии.
- **Подтверждение:** Confirmed (по архитектуре кода).
- **Приоритет:** High

## K-3. Динамическая сборка SQL для IN-списков
- **Файлы:** `SOURCE_CODE/pc/src/database/Database.cpp`, `ProfilesRepo.cpp`, `RoutesRepo.cpp`
- **Проблема:** большие списки ID формируются в строку `WHERE id IN (1,2,3,...)`, что defeats prepared statement cache и увеличивает overhead парсинга.
- **Подтверждение:** Confirmed.
- **Приоритет:** Medium

## K-4. ZapretManager: пропуск `--new` при пустом tcpPorts
- **Файл:** `SOURCE_CODE/pc/src/configs/zapret/ZapretManager.cpp` (строка ~322)
- **Код:**
  ```cpp
  if (!udpPorts.isEmpty() && !preset.udpArgs.isEmpty()) {
      if (!args.isEmpty() && !tcpPorts.isEmpty()) args << "--new";
      ...
  }
  ```
- **Проблема:** если настроены только UDP-порты, разделитель `--new` не добавляется, хотя `args` уже содержит `--wf-raw`, что может дать некорректную командную строку winws.
- **Подтверждение:** Confirmed (код).
- **Приоритет:** Medium

## K-5. useXrayVless: case-sensitive проверки
- **Файл:** `SOURCE_CODE/pc/src/configs/common/utils.cpp` (строка ~50)
- **Проблема:** сравнения `type == "xhttp"`, `security == "reality"`, `encryption != "none"` чувствительны к регистру; ссылки с другим регистром не распознаются.
- **Подтверждение:** Confirmed (код).
- **Приоритет:** Low
