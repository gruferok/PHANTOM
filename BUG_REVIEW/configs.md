# Configuration Subsystem — подтвержденные баги

## G-1. load_opt: проверка ключа без проверки типа (YAML)
- **Файл:** `SOURCE_CODE/pc/src/configs/sub/clash.cpp`
- **Проблема:** `load_opt` проверяет наличие ключа, но не тип узла; неожиданный тип (sequence vs string) может бросить исключение.
- **Подтверждение:** Confirmed (отчёт configs).
- **Приоритет:** Medium

## G-2. std::stoi ошибки маскируются нулём
- **Файл:** `SOURCE_CODE/pc/src/configs/sub/clash.cpp` (`from_node`)
- **Проблема:** исключения `std::stoi` перехватываются и значение устанавливается в 0, скрывая ошибки парсинга.
- **Подтверждение:** Confirmed.
- **Приоритет:** Medium

## G-3. parseHeaderPairs: тихий возврат пустого списка
- **Файл:** `SOURCE_CODE/pc/src/configs/common/utils.cpp` (`parseHeaderPairs`)
- **Проблема:** при ошибке разбора кавычек возвращается пустой `QStringList` без диагностики.
- **Подтверждение:** Confirmed (код).
- **Приоритет:** Low

## G-4. CIDR/IP-prefix логика чувствительна к границам
- **Файл:** `SOURCE_CODE/pc/src/configs/generate.cpp`
- **Проблема:** сложная логика CIDR/IP prefix, смешение IPv4/IPv6; требуется покрытие тестами (риск off-by-one).
- **Подтверждение:** Confirmed (риск, код).
- **Приоритет:** Medium

## G-5. RawUpdater::update: O(N) startsWith-цепочка
- **Файл:** `SOURCE_CODE/pc/src/configs/sub/GroupUpdater.cpp`
- **Проблема:** длинная цепочка `startsWith()` для определения протокола; деградирует при росте списка.
- **Подтверждение:** Confirmed.
- **Приоритет:** Low

## G-6. Manual string concat для WinDivert filter
- **Файл:** `SOURCE_CODE/pc/src/configs/zapret/ZapretManager.cpp`
- **Проблема:** ручная конкатенация фильтра WinDivert; риск инъекции при будущих параметрах из пользовательского ввода.
- **Подтверждение:** Confirmed (риск).
- **Приоритет:** Low
