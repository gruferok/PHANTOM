# G. Сборка, дистрибуция, документация (V-D01…V-D08)

Это волна W0 (V-D01…V-D06) и W6 (V-D07, V-D08). W0 идёт первой не потому, что дефекты «важные», а потому,
что **без неё остальные 59 карточек нельзя ни проверить, ни починить**: `gen/*.pb.go` и `phantomcore.aar`
отсутствуют, то есть ни ядро, ни телефон из чистого клона не собираются.

Общий результат волны W0 — четыре команды на чистой машине:

```bash
git clone <repo> && cd PHANTOM
git lfs pull                                   # бинарники и aar
./SOURCE_CODE/pc/build.sh                      # или build.ps1 / build_macos.sh
cd SOURCE_CODE/mobile && ./gradlew :app:assembleDebug
```

---

## V-D01 · `gen/libcore.pb.go` не существует и игнорируется git
`H (build)` · волна **W0** · оценка **M** · зависит от: —

**Причина.** `SOURCE_CODE/core/.gitignore:7-8` игнорирует `server/gen/*.pb.go`; в `core/server/gen/` лежит
только `libcore.proto`. При этом `dispatch.go:4` и `server.go:4` импортируют `ThroneCore/gen`, то есть ядро
не компилируется **вообще**. Шага генерации нет ни в одном скрипте и ни в `BUILD_INSTRUCTIONS.md`.

**Правки.**
1. `SOURCE_CODE/core/.gitignore` — удалить строки 7-8 (сгенерированный код в репозитории, как в большинстве
   Go-проектов с protobuf).
2. `SOURCE_CODE/core/Makefile` (новый) — цель `proto`:
   `protoc --go_out=. --go_opt=paths=source_relative server/gen/libcore.proto` с проверкой версий
   `protoc`/`protoc-gen-go` (пин в `tools.go`/`go.mod`).
3. Сгенерировать и закоммитить `SOURCE_CODE/core/server/gen/libcore.pb.go`.
4. `.github/workflows/ci.yml` — джоб `proto-up-to-date`: `make proto` + `git diff --exit-code` (ловушка: если
   кто-то правит `.proto` и забывает перегенерировать).
5. `DOCUMENTATION/BUILD_INSTRUCTIONS.md` — раздел «Генерация protobuf» с версиями и командой.

**Код (Makefile).**
```make
PROTOC ?= protoc
PROTOC_GEN_GO ?= protoc-gen-go

proto:
	$(PROTOC) --plugin=protoc-gen-go=$(PROTOC_GEN_GO) \
		--go_out=. --go_opt=paths=source_relative \
		server/gen/libcore.proto
```

**Совместимость.** Файл генерируется из того же `.proto`, что уже используется; байтовый формат не меняется.

**Тест.** CI-джоб `proto-up-to-date`; локально — `go build ./...` из `SOURCE_CODE/core/server` (сейчас падает
с «no required module provides package ThroneCore/gen»).

**Риск.** Низкий: единственный риск — рассинхрон версий `protoc-gen-go`; закрыт джобом и пином.

---

## V-D02 · `phantomcore.aar` отсутствует, а три источника говорят разное
`H (build)` · волна **W0** · оценка **M** · зависит от: V-D01

**Причина.** `SOURCE_CODE/mobile/app/libs/` содержит только `.gitignore`;
`mobile/core/build.gradle.kts:18` объявляет `api(files("../app/libs/phantomcore.aar"))`; при этом
`BUILD_INSTRUCTIONS.md:52` утверждает, что готовый aar «уже включён»; `.gitattributes:4` требует LFS для
`*.aar`. Три источника — три разных ответа; на чистом клоне `:app:assembleDebug` падает.

**Правки.**
1. Выбрать политику и записать её в `BUILD_INSTRUCTIONS.md`: aar **в репозитории через LFS** (паллиатив,
   см. «Риск»), сборка — `SOURCE_CODE/core/gomobile/build.ps1` (уже есть) → `mobile/app/libs/phantomcore.aar`
   + `phantomcore.aar.sha256`.
2. `SOURCE_CODE/mobile/app/libs/.gitignore` — удалить (`*.aar` больше не игнорируется; LFS-фильтр в
   `.gitattributes` остаётся).
3. `BUILD_INSTRUCTIONS.md:52` — заменить «уже включён» на точную инструкцию сборки aar и требования
   (`gomobile bind`, NDK, Go).
4. CI-джоб `aar-verify`: файл существует, не является LFS-указателем (`head -c 100 | grep -q "version
   https://git-lfs"` → fail), `sha256sum -c phantomcore.aar.sha256`.
5. **Build-stamp внутри aar.** `build.ps1` пишет в архив `META-INF/phantomcore-build.txt`:
   `git rev-parse HEAD:SOURCE_CODE/core/server` + `go version` + дата. CI-джоб сравнивает метку с текущим
   деревом ядра и падает при расхождении. Без этого aar может годами не соответствовать Go-коду, и это не
   проявится ни одним тестом — только странным поведением на устройстве.

**Код.** Правок кода нет: конфигурация, скрипты, документ.

**Совместимость.** Gradle-путь (`../app/libs/phantomcore.aar`) не меняется — меняется только способ
доставки файла в репозиторий.

**Тест.** CI-джоб `aar-verify` + `:app:assembleDebug` на чистом клоне после `git lfs pull`.

**Риск.** Средний: aar в LFS — это десятки мегабайт в истории git, и он может разойтись с Go-кодом
(расхождение ловится build-stamp, п. 5, но не предотвращается).
Правильное решение — собирать aar в CI и публиковать как артефакт релиза; в план внесено как «следующий шаг»,
чтобы W0 не растянулась на неделю.

---

## V-D03 · В документации Go 1.22+, в `go.mod` — 1.26
`L` · волна **W0** · оценка **S** · зависит от: —

**Причина.** `BUILD_INSTRUCTIONS.md:14,49` требует «Go 1.22+»; `SOURCE_CODE/core/server/go.mod:3` —
`go 1.26`. С 1.21 Go отказывается собирать модуль, если тулчейн старше указанного в `go.mod`, так что
инструкция гарантированно приводит к ошибке.

**Правки.**
1. `BUILD_INSTRUCTIONS.md:14,49` — версия берётся из `go.mod` (одно число, один источник).
2. CI — `actions/setup-go` с `go-version-file: SOURCE_CODE/core/server/go.mod` (а не хардкод).
3. Проверка: джоб `docs-line-refs` (см. V-D08) сверяет строку «Go x.y» в документе с `go.mod`.

**Код.** Документ + YAML.

**Совместимость.** Не влияет на код.

**Тест.** CI: сборка ядра на версии из `go.mod`; `go vet ./...`.

**Риск.** Нет.

---

## V-D04 · `myproto.cmake` ищет `.proto` в несуществующем пути
`M (build)` · волна **W0** · оценка **S** · зависит от: —

**Причина.** `SOURCE_CODE/pc/cmake/myproto.cmake:3`:
`spb_protobuf_generate_cpp(PROTO_SRCS PROTO_HDRS core/server/gen/libcore.proto)` — путь относительно
`SOURCE_CODE/pc` (каталог, из которого включается cmake-файл), то есть ищется
`SOURCE_CODE/pc/core/server/gen/libcore.proto`. Ядро лежит **рядом** (`SOURCE_CODE/core`), поэтому файла нет и
конфигурация CMake падает.

**Правки.**
1. `myproto.cmake:3` — `../core/server/gen/libcore.proto`.
2. `myproto.cmake:1-8` — явная проверка с внятной ошибкой:
```cmake
set(PHANTOM_CORE_PROTO "${CMAKE_CURRENT_SOURCE_DIR}/../core/server/gen/libcore.proto")
if(NOT EXISTS "${PHANTOM_CORE_PROTO}")
    message(FATAL_ERROR "Не найден ${PHANTOM_CORE_PROTO}: ядро должно лежать в SOURCE_CODE/core рядом с pc")
endif()
spb_protobuf_generate_cpp(PROTO_SRCS PROTO_HDRS "${PHANTOM_CORE_PROTO}")
```
3. `SOURCE_CODE/pc/CMakeLists.txt` — include-каталог сгенерированных заголовков (проверить, что он указывает
   на каталог сборки, где `spb` кладёт `.pb.h`).

**Код.** См. выше.

**Совместимость.** Меняется только путь; имена классов/файлов не меняются.

**Тест.** `cmake -S SOURCE_CODE/pc -B build` на чистом клоне; CI-джоб `pc-configure`.

**Риск.** Низкий: если у кого-то ядро лежит в `pc/core` (старая раскладка), он получит явную ошибку с
объяснением.

---

## V-D05 · `versionCode = 1` / `versionName = "1.0"` и нет подписи release
`L` · волна **W0** · оценка **M** · зависит от: —

**Причина.** `mobile/app/build.gradle.kts:16-17` — `versionCode = 1`, `versionName = "1.0"`, при этом в
`MOBILE_RELEASE/` лежат APK линии 1.0.5. У `release` нет `signingConfig`: собранный release-APK не
устанавливается поверх предыдущего (разные ключи), а `versionCode = 1` не даёт обновиться вообще.

**Правки.**
1. `SOURCE_CODE/mobile/version.properties` (новый): `versionCode=105`, `versionName=1.0.5` (взять текущую
   линию из `MOBILE_RELEASE/`).
2. `mobile/app/build.gradle.kts` — читать файл:
```kotlin
val versionProps = java.util.Properties().apply {
    load(rootProject.file("version.properties").inputStream())
}
android { defaultConfig {
    versionCode = versionProps["versionCode"].toString().toInt()
    versionName = versionProps["versionName"].toString()
} }
```
3. `signingConfigs.release` — из переменных окружения `PHANTOM_KEYSTORE`, `PHANTOM_KEYSTORE_PASSWORD`,
   `PHANTOM_KEY_ALIAS`, `PHANTOM_KEY_PASSWORD`; при их отсутствии release-сборка **падает** с текстом, а не
   собирается без подписи.
4. `BUILD_INSTRUCTIONS.md` — как выпускать релиз (ключи не в репозитории).

**Код.** См. выше; ключи только через env.

**Совместимость.** Первый APK с новым ключом нельзя установить «поверх» — пользователю нужна переустановка;
это фиксируется в release-заметках. Дальше обновления работают.

**Тест.** CI: `./gradlew :app:assembleRelease` без env → падение с понятным текстом; с env — APK с
`versionCode = 105` (проверка `aapt dump badging`).

**Риск.** Средний: смена ключа подписи — необратимая операция для пользователей. Ключ должен совпасть с тем,
которым подписаны текущие APK в `MOBILE_RELEASE/`; если он утерян, это отдельное решение владельца проекта.

---

## V-D06 · Бинарники в репозитории — LFS-указатели 133 байта, а слово «lfs» нигде не упомянуто
`M` · волна **W0** · оценка **S** · зависит от: V-D02

**Причина.** `PC_CLEAN_BUILD/PHANTOM.exe`, `geoip.dat`, `MOBILE_RELEASE/*.apk` — 133-байтные LFS-указатели
(проверено `stat` + `head`), `.gitattributes:1-4` включает LFS для `exe/apk/dat/aar`, а `lfs` не встречается
ни в `README.md`, ни в `DOCUMENTATION/`. Пользователь клонирует репозиторий, запускает «готовый» бинарник и
получает текстовый файл.

**Правки.**
1. `README.md` — раздел «Клонирование»: `git lfs install && git lfs pull` до любых запусков.
2. `DOCUMENTATION/BUILD_INSTRUCTIONS.md` — то же + как проверить (`git lfs ls-files`, `file PHANTOM.exe`).
3. CI-джоб `no-lfs-pointers`: `git lfs ls-files --size` и проверка, что в рабочем дереве нет файлов,
   начинающихся с `version https://git-lfs.github.com/spec/v1`.
4. `.github/workflows/ci.yml` — `actions/checkout` с `lfs: true`.

**Код.** Документ + YAML.

**Совместимость.** Не влияет на код.

**Тест.** CI-джоб `no-lfs-pointers`; ручная проверка «клон → lfs pull → запуск».

**Риск.** Низкий.

---

## V-D07 · `AGENTS.md` с абсолютными путями и ссылкой на отсутствующий файл
`L` · волна **W6** · оценка **S** · зависит от: —

**Причина.** `SOURCE_CODE/mobile/AGENTS.md` содержит абсолютные пути `C:\WORKS\…`, которых нет ни у кого,
кроме автора. `KNOWLEDGE_AND_MEMORY/BUGFIX_CASE_STUDIES.md:58` ссылается на `.claude/tools/ApiCheck.java`,
которого в репозитории нет.

**Правки.**
1. `AGENTS.md` — пути относительные от корня репозитория.
2. `KNOWLEDGE_AND_MEMORY/BUGFIX_CASE_STUDIES.md:58` — либо добавить `ApiCheck.java`, либо переписать абзац
   без ссылки на несуществующий инструмент (предпочтительно второе: инструмент специфичен для машины
   автора).
3. CI-джоб `docs-paths`: grep на `[A-Z]:\\\\` в `*.md` и проверка существования файлов, упомянутых как
   `path/to/file.ext` в обратных кавычках.

**Код.** Документы.

**Совместимость.** Не влияет на код.

**Тест.** CI-джоб `docs-paths`.

**Риск.** Нет.

---

## V-D08 · `AUDIT_REPORTS` противоречат друг другу и коду
`L (info)` · волна **W6** · оценка **S** · зависит от: V-D07 (общий джоб `docs-paths`)

**Причина.** `AUDIT_REPORTS/summary.md` п. 2 («утечка `openReaders`») и п. 3 («`std::thread`») противоречат
`AUDIT_REPORTS/concurrency.md` §2 (`Refuted`) и коду: `std::thread` в `pc/src|include` не встречается,
`StatementPtr` создаётся **до** `bindArgs` (`Database.h:181-193`). Номера строк в `concurrency.md` §3
(`546,593`) не соответствуют реальным (`706,753`). Читатель отчётов получает ложную картину.

**Правки.**
1. `AUDIT_REPORTS/summary.md` — п. 2 и 3 переписать как «опровергнуто» со ссылкой на `concurrency.md` §2.
2. `AUDIT_REPORTS/concurrency.md` §3 — исправить ссылки на строки (`ProfilesRepo.cpp:706,753`).
3. В шапку каждого отчёта — коммит, на котором он сделан, и дату; ссылки на строки без коммита считать
   недействительными.
4. CI-джоб `docs-line-refs` — извлекает `файл:строка` из `*.md` и проверяет, что файл существует и в нём есть
   такая строка (для отчётов, помеченных актуальными).

**Код.** Документы + скрипт `ci/check_line_refs.py` (~40 строк).

**Совместимость.** Не влияет на код; отчёты становятся проверяемыми.

**Тест.** CI-джоб `docs-line-refs` на текущем дереве (после правок — зелёный).

**Риск.** Низкий: скрипт может шуметь на исторических отчётах — поэтому он проверяет только документы с
пометкой «актуально на коммит».

---

## Сводка

| ID | Волна | Оценка | Зависит от | Основная точка правки |
|---|---|---|---|---|
| V-D01 | W0 | M | — | `core/.gitignore:7-8`, `core/Makefile`, `server/gen/libcore.pb.go` |
| V-D02 | W0 | M | V-D01 | `mobile/app/libs/`, `mobile/core/build.gradle.kts:18`, `BUILD_INSTRUCTIONS.md:52` |
| V-D03 | W0 | S | — | `BUILD_INSTRUCTIONS.md:14,49`, CI `setup-go` |
| V-D04 | W0 | S | — | `pc/cmake/myproto.cmake:3` |
| V-D05 | W0 | M | — | `mobile/app/build.gradle.kts:16-17`, `version.properties` (новый) |
| V-D06 | W0 | S | V-D02 | `README.md`, `BUILD_INSTRUCTIONS.md`, CI `no-lfs-pointers` |
| V-D07 | W6 | S | — | `mobile/AGENTS.md`, `BUGFIX_CASE_STUDIES.md:58` |
| V-D08 | W6 | S | V-D07 | `AUDIT_REPORTS/summary.md`, `concurrency.md` §3, `ci/check_line_refs.py` |

**Порядок:** V-D01 → V-D04 (сначала ядро собирается) → V-D02 → V-D06 (aar + LFS) → V-D03, V-D05 (версии и
подпись) → V-D07, V-D08 (документы, W6).

**Гейт:** `ci:clean-build` (пк + телефон + ядро), `ci:proto-up-to-date`, `ci:aar-verify`,
`ci:no-lfs-pointers`, `ci:docs-paths`, `ci:docs-line-refs`.
