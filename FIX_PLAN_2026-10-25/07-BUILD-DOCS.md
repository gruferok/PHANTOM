# G. Сборка, дистрибуция, документация (V-D01…V-D08)

Вся эта часть — волна **W0** (кроме V-D07/V-D08 — W6), потому что без неё нельзя ни собрать, ни проверить
остальные исправления из чистого клона.

**Определение готовности W0:** в чистом клоне на чистой машине выполняются ровно четыре команды:

```bash
git lfs install && git lfs pull
cd SOURCE_CODE/core/server && ./gen/generate.sh && go build ./...
cd SOURCE_CODE/pc && cmake -S . -B build -DPHANTOM_BUILD_TESTS=ON && cmake --build build
cd SOURCE_CODE/mobile && ./gradlew :app:assembleDebug
```

---

#### V-D01 · `core/server/gen/*.pb.go` в `.gitignore`, шага генерации нет
`H (build)` · волна **W0** · оценка **M**

**Причина.** `core/.gitignore:6-7` исключает `server/gen/*.pb.go`; в `core/server/gen/` только `libcore.proto`;
`dispatch.go:4` и `server.go:4` импортируют `ThroneCore/gen`; шага генерации нет ни в скриптах, ни в
`DOCUMENTATION/BUILD_INSTRUCTIONS.md`. Ядро из чистого клона не собирается.

**Правки.**
1. `SOURCE_CODE/core/.gitignore:6-7` — удалить строки про `*.pb.go`; попутно удалить `*.json` (строка 4):
   она исключает тестовые фикстуры и `srslist.json`.
2. `SOURCE_CODE/core/server/gen/generate.sh` (новый) — воспроизводимая генерация с пином версии плагина.
3. `SOURCE_CODE/core/server/dispatch.go:1-10` — директива `//go:generate ./gen/generate.sh`.
4. Сгенерировать и **закоммитить** `libcore.pb.go` (+ `*_grpc.pb.go`, если плагин его создаёт).
5. `DOCUMENTATION/BUILD_INSTRUCTIONS.md` §1.2 — вставить шаг генерации перед `go build`.
6. CI-джоб `proto-up-to-date`: `./gen/generate.sh && git diff --exit-code`.

**Код (`generate.sh`).**
```bash
#!/usr/bin/env bash
# Генерирует gen/libcore.pb.go. Версия плагина фиксирована: иначе каждый запуск
# даёт другой файл и CI-проверка «нет diff» превращается в шум.
set -euo pipefail
cd "$(dirname "$0")"
GOFLAGS= go install google.golang.org/protobuf/cmd/protoc-gen-go@v1.36.5
protoc --version
protoc \
  --proto_path=. \
  --go_out=. --go_opt=paths=source_relative \
  libcore.proto
```

**Совместимость.** Сгенерированный код соответствует `syntax = "proto2"` и `go_package = "./;gen"`; имена
типов совпадают с теми, что уже используются (`gen.LoadConfigReq`, `gen.LibcoreServiceServer`) — проверяется
компиляцией.

**Тест.** `ci:proto-up-to-date` + джоб `go-build` (см. W0). Локально: удалить `gen/libcore.pb.go`, выполнить
`./gen/generate.sh` — файл появился, `go build ./...` проходит.

**Риск.** Средний: если у автора другой `protoc`, файл будет отличаться косметически. Митигация: пин
`protoc` в docs (≥ 3.20) и сравнение в CI только после генерации тем же скриптом.

---

#### V-D02 · `phantomcore.aar` отсутствует, три источника противоречат друг другу
`H (build)` · волна **W0** · оценка **M**

**Причина.** `mobile/app/libs/` — только `.gitignore`; `mobile/core/build.gradle.kts:18` —
`api(files("../app/libs/phantomcore.aar"))`; `BUILD_INSTRUCTIONS.md:52` — «готовый … уже включен»;
`.gitattributes:4` — `*.aar filter=lfs`. Сборка Android падает с невнятной ошибкой.

**Правки.**
1. Собрать `.aar` (`core/server/mobile/phantomcore/build.ps1`) и закоммитить через LFS вместе с
   `phantomcore.aar.sha256`.
2. `mobile/core/build.gradle.kts` — понятная ошибка вместо «file not found»:
```kotlin
val aar = file("../app/libs/phantomcore.aar")
require(aar.exists()) {
    "Нет $aar. Соберите ядро: powershell core/server/mobile/phantomcore/build.ps1 " +
    "(или `git lfs pull`, если файл хранится в LFS)."
}
```
3. `DOCUMENTATION/BUILD_INSTRUCTIONS.md:49-56` — переписать: файл в репозитории через LFS, при изменении
   Go-кода — пересобрать, команда и требования (Go, gomobile, NDK) — рядом.
4. CI-джоб `aar-verify`: `sha256sum` против `phantomcore.aar.sha256` плюс **build-stamp**: `build.ps1`
   кладёт в aar файл `assets/phantomcore-build.txt` (`git rev-parse HEAD:SOURCE_CODE/core/server` + `go version`),
   CI сравнивает его с текущим деревом ядра. Без этой проверки aar может годами не соответствовать Go-коду —
   и это не проявится ни одним тестом, пока кто-то не поймает расхождение поведения.
5. `README.md` — требование `git lfs install` (сейчас слово `lfs` в README не встречается — см. V-D06).

**Совместимость.** Для тех, кто клонирует без LFS, добавляется явная ошибка с инструкцией вместо загадочного
отсутствия файла.

**Тест.** CI: чистый клон → `git lfs pull` → `./gradlew :app:assembleDebug` → APK собран. Негативный тест:
удалить `phantomcore.aar` → сообщение из п. 2 (проверяется в CI-джобе, который ожидает ненулевой код и текст).

**Риск.** Средний: размер `.aar` десятки МБ в истории git, и артефакт может разойтись с ядром (снимается
build-stamp из п. 4). Альтернатива (рекомендуется как следующий шаг) —
хранить в релизах и скачивать в CI; в плане зафиксирован LFS как минимальное изменение.

---

#### V-D03 · Документация требует Go 1.22+, `go.mod` — `go 1.26`
`L` · волна **W0** · оценка **S**

**Правки.**
1. `DOCUMENTATION/BUILD_INSTRUCTIONS.md:14,49` — заменить «Go 1.22+» на «Go 1.26+ (см. `core/server/go.mod`)».
2. `SOURCE_CODE/core/server/go.mod:3` — при желании снизить требование: `go 1.24` + `GOTOOLCHAIN=auto`
   (если используемые API это позволяют). Решение фиксируется в PR; по умолчанию — поднять документацию.
3. CI — проверка рассинхрона: скрипт `ci/check_go_version.sh` сравнивает строку `go ` из `go.mod` с
   упоминанием в `BUILD_INSTRUCTIONS.md`.

**Тест.** CI-скрипт (падает при расхождении).

**Риск.** Низкий.

---

#### V-D04 · `myproto.cmake` ищет proto относительно `pc/`
`M (build)` · волна **W0** · оценка **S**

**Причина.** `SOURCE_CODE/pc/cmake/myproto.cmake:3` — `core/server/gen/libcore.proto` относительно `pc/`;
в раскладке репозитория ядро — сосед (`SOURCE_CODE/core/server/gen/libcore.proto`), поэтому C++-сборка не
находит proto.

**Правки.**
1. `pc/cmake/myproto.cmake:1-5` — путь через кэш-переменную с дефолтом на соседний каталог.
2. `pc/CMakeLists.txt` — `set(PHANTOM_CORE_PROTO ... CACHE FILEPATH "...")` рядом с другими путями.
3. `BUILD_INSTRUCTIONS.md` §1.3 — упомянуть переменную для нестандартной раскладки.

**Код.**
```cmake
add_subdirectory(3rdparty/simple-protobuf)

set(PHANTOM_CORE_PROTO
    "${CMAKE_CURRENT_SOURCE_DIR}/../core/server/gen/libcore.proto"
    CACHE FILEPATH "Путь к libcore.proto (ядро лежит рядом с pc/, а не внутри)")
if (NOT EXISTS "${PHANTOM_CORE_PROTO}")
    message(FATAL_ERROR "Не найден ${PHANTOM_CORE_PROTO}. Укажите -DPHANTOM_CORE_PROTO=...")
endif()

spb_protobuf_generate_cpp(PROTO_SRCS PROTO_HDRS "${PHANTOM_CORE_PROTO}")
```

**Тест.** CI: `cmake -S SOURCE_CODE/pc -B build` без дополнительных `-D` → конфигурация успешна.
Негативный: `-DPHANTOM_CORE_PROTO=/nonexistent` → `FATAL_ERROR` с текстом.

**Риск.** Низкий.

---

#### V-D05 · `versionCode = 1`, `versionName = "1.0"`, нет подписи релиза
`L` · волна **W0** · оценка **M**

**Причина.** `mobile/app/build.gradle.kts:16-17` — константы, при том что в `MOBILE_RELEASE/` лежат APK линии
1.0.5; `signingConfig` у release нет → собрать подписанный релиз из CI нельзя.

**Правки.**
1. `SOURCE_CODE/mobile/version.properties` (новый) — `versionCode=…`, `versionName=…`, `versionNameSuffix=`.
2. `mobile/app/build.gradle.kts:9-40` — читать файл, вычислять `versionCode` (монотонный) и `versionName`.
3. `mobile/app/build.gradle.kts` — `signingConfigs.release` из переменных окружения
   (`PHANTOM_KEYSTORE`, `PHANTOM_KEYSTORE_PASSWORD`, `PHANTOM_KEY_ALIAS`, `PHANTOM_KEY_PASSWORD`); если их нет —
   release собирается неподписанным, но с явным предупреждением в логе.
4. CI-джоб `apk-version`: `aapt2 dump badging` и сверка с `version.properties`.
5. `DOCUMENTATION/BUILD_INSTRUCTIONS.md` §2.3 — шаг подписи.

**Код.**
```kotlin
val versionProps = java.util.Properties().apply {
    file("../version.properties").inputStream().use { load(it) }
}
android {
    defaultConfig {
        versionCode = versionProps.getProperty("versionCode").toInt()
        versionName = versionProps.getProperty("versionName")
    }
    signingConfigs {
        create("release") {
            val store = System.getenv("PHANTOM_KEYSTORE") ?: return@create
            storeFile = file(store)
            storePassword = System.getenv("PHANTOM_KEYSTORE_PASSWORD")
            keyAlias = System.getenv("PHANTOM_KEY_ALIAS")
            keyPassword = System.getenv("PHANTOM_KEY_PASSWORD")
        }
    }
}
```

**Совместимость.** `versionCode` должен быть больше, чем у установленных сборок (1.0.5 → минимум 6);
в `version.properties` ставится `versionCode=1050, versionName=1.0.5` — проверить по `MOBILE_RELEASE/`.

**Тест.** CI-джоб + локально: `./gradlew :app:assembleRelease` без env → APK без подписи и предупреждение;
с env → `apksigner verify` проходит.

**Риск.** Низкий.

---

#### V-D06 · Бинарники в репозитории — LFS-указатели, но LFS нигде не упомянут
`M` · волна **W0** · оценка **S**

**Причина.** `PC_CLEAN_BUILD/PHANTOM.exe`, `geoip.dat`, `MOBILE_RELEASE/*.apk` — 133-байтные указатели
(`.gitattributes:1-4`), а слово `lfs` не встречается ни в `README.md`, ни в `DOCUMENTATION/`.

**Правки.**
1. `README.md` — раздел «Клонирование»: `git lfs install && git lfs pull`; что делать без LFS.
2. `DOCUMENTATION/BUILD_INSTRUCTIONS.md` — тот же шаг первым пунктом.
3. CI-джоб `no-lfs-pointers`: проверка, что ни один файл `*.exe|*.apk|*.dat|*.aar` не начинается с
   `version https://git-lfs`.
4. Решение по политике (в PR): бинарники остаются в LFS; `PC_CLEAN_BUILD/` помечается «артефакт релиза, не для
   правок».

**Тест.** CI-джоб; локально `git lfs pull` → `file PC_CLEAN_BUILD/PHANTOM.exe` даёт PE32, а не ASCII.

**Риск.** Низкий.

---

#### V-D07 · `AGENTS.md` с абсолютными путями `C:\WORKS\…`, ссылка на несуществующий файл
`L` · волна **W6** · оценка **S**

**Правки.**
1. `SOURCE_CODE/mobile/AGENTS.md` — заменить абсолютные пути на относительные (`SOURCE_CODE/mobile/...`).
2. `KNOWLEDGE_AND_MEMORY/BUGFIX_CASE_STUDIES.md:58` — либо добавить `.claude/tools/ApiCheck.java` в репозиторий,
   либо убрать ссылку и описать проверку командами (что предпочтительнее: файла нет и он не нужен).
3. Добавить в `AGENTS.md` примечание о том, что пути в документе относительны корню репозитория.

**Тест.** CI-джоб `docs-paths`: grep по `DOCUMENTATION/`, `KNOWLEDGE_AND_MEMORY/`, `*.md` в `SOURCE_CODE`
на `[A-Z]:\\` → пусто; проверка существования всех путей во «внутренних ссылках» (скрипт на 20 строк).

**Риск.** Нет.

---

#### V-D08 · `AUDIT_REPORTS/summary.md` противоречит `concurrency.md` и коду
`L (info)` · волна **W6** · оценка **S**

**Правки.**
1. `AUDIT_REPORTS/summary.md` — пункты 2 («утечка `openReaders`») и 3 («`std::thread`») помечены как
   **опровергнутые** со ссылкой на `concurrency.md` §2 и на код: `std::thread` в `pc/src|include` не
   встречается, `StatementPtr` создаётся до `bindArgs` (`Database.h:181-193`).
2. `AUDIT_REPORTS/concurrency.md` §3 — исправить номера строк: `ProfilesRepo::SaveTraffic` — `:699-711`
   (не `546`), `ProfilesRepo::SaveBatch` — `:752-754` (не `593`).
3. Добавить в шапку `AUDIT_REPORTS/README` (или summary) дату и коммит, на котором отчёт актуален: сейчас
   номера строк «плывут» и читатель не понимает, к какой версии они относятся.

**Тест.** CI-джоб `docs-line-refs` (мягкий, предупреждение): для файлов из `AUDIT_REPORTS/*.md` проверять,
что указанные `файл:строка` существуют и строка не пуста. Для отчётов верификации (`REVIEW_VERIFICATION_*`)
этот же скрипт обязателен (сейчас проверено вручную).

**Риск.** Нет.

---

## Итог по части G

| ID | Волна | Оценка | Основная точка правки |
|---|---|---|---|
| V-D01 | W0 | M | `core/.gitignore`, `core/server/gen/generate.sh`, `dispatch.go:1-10`, BUILD_INSTRUCTIONS §1.2 |
| V-D02 | W0 | M | `mobile/app/libs/phantomcore.aar` (LFS), `core/build.gradle.kts:18` |
| V-D03 | W0 | S | `BUILD_INSTRUCTIONS.md:14,49` |
| V-D04 | W0 | S | `pc/cmake/myproto.cmake:1-5` |
| V-D05 | W0 | M | `mobile/app/build.gradle.kts:9-40` + `version.properties` |
| V-D06 | W0 | S | `README.md`, `BUILD_INSTRUCTIONS.md`, CI |
| V-D07 | W6 | S | `SOURCE_CODE/mobile/AGENTS.md`, `KNOWLEDGE_AND_MEMORY/BUGFIX_CASE_STUDIES.md:58` |
| V-D08 | W6 | S | `AUDIT_REPORTS/summary.md`, `concurrency.md` §3 |
