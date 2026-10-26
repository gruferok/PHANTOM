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
1. `SOURCE_CODE/core/.gitignore:7-8` — удалить обе строки (сгенерированный код живёт в репозитории).
2. `SOURCE_CODE/core/server/gen/libcore.proto:4` — `option go_package = "./;gen";` заменить на
   `option go_package = "ThroneCore/gen;gen";`: модуль объявлен как `ThroneCore` в
   `SOURCE_CODE/core/server/go.mod:1`, корень модуля — каталог `server/`, поэтому `server/gen` и есть
   `ThroneCore/gen` (именно так его импортируют `dispatch.go:4` и `server.go:4`).

   **Проверено запуском** (`tools/verify/run_all.py --only=C`, protoc 7.35.1 + protoc-gen-go v1.36.11), и
   прежняя формулировка карточки («современный `protoc-gen-go` отвергает `./;gen`») **неверна**:
   * `./;gen` принимается без ошибки; с `paths=import` файл просто падает в корень вывода (`old.pb.go`
     вместо `gen/old.pb.go`), с `paths=source_relative` путь вывода вообще не зависит от `go_package`;
   * отвергается другой вариант — `option go_package = "gen";` без `/` и без точки: `protoc-gen-go: invalid
     Go import path "gen" ... must contain at least one period ('.') or forward slash ('/')`;
   * настоящая причина правки — **второй** `.proto`, который импортирует `libcore.proto`: его
     сгенерированный Go-файл берёт путь из `go_package` и получает `import _ "./"`, после чего
     `go build` отвечает `"./" is relative, but relative import paths are not supported in module mode`.
     Это воспроизведено в `tools/verify/run_all.py` (проверка «go build rejects the relative import»).
3. `SOURCE_CODE/core/server/Makefile` (новый; **в корне модуля**, а не в `SOURCE_CODE/core`) — цель `proto`:
   `protoc --go_out=. --go_opt=paths=source_relative gen/libcore.proto` (запуск из `server/`), с проверкой
   версий `protoc`/`protoc-gen-go` (пин в `tools.go`).
4. Сгенерировать и закоммитить `SOURCE_CODE/core/server/gen/libcore.pb.go` (+ `libcore_grpc.pb.go`, если
   используется gRPC-код: `dispatch.go` вызывает обработчики напрямую, но `var _ gen.LibcoreServiceServer`
   требует сгенерированного интерфейса — значит grpc-плагин тоже нужен).
5. `.github/workflows/ci.yml` — джоб `proto-up-to-date`: `make -C SOURCE_CODE/core/server proto` +
   `git diff --exit-code` (ловушка: если кто-то правит `.proto` и забывает перегенерировать).
6. `DOCUMENTATION/BUILD_INSTRUCTIONS.md` — раздел «Генерация protobuf»: версии плагинов и команда из п. 3.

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

**Что проверено.** `SOURCE_CODE/mobile/app/libs/` содержит один файл — `.gitignore` с единственной строкой
`phantomcore-sources.jar` (24 байта); `mobile/core/build.gradle.kts:18` —
`api(files("../app/libs/phantomcore.aar"))`; `BUILD_INSTRUCTIONS.md:52` утверждает, что готовый aar «уже
включен в `SOURCE_CODE/mobile/app/libs/`»; `.gitattributes:4` включает LFS для `*.aar`; скрипт сборки лежит в
`SOURCE_CODE/core/server/mobile/phantomcore/build.ps1` и существует (1696 байт) — именно его и вызывает
инструкция (`:55`).

**Причина (исправлено против карточки).** Карточка предлагала «удалить `app/libs/.gitignore`, потому что
`*.aar` больше не игнорируется». Это неверно на обоих пунктах: (а) `app/libs/.gitignore` игнорирует
`phantomcore-sources.jar`, а не aar; (б) aar действительно игнорируется, но другим файлом —
`SOURCE_CODE/mobile/.gitignore:7`: `app/libs/*.aar` (проверено `git check-ignore -v`: правило срабатывает
именно оттуда). То есть три источника расходятся не в трёх местах, а в четырёх, и настоящая причина
отсутствия файла — игнор-правило уровнем выше, из-за которого LFS-фильтр из `.gitattributes` не имеет что
фильтровать. На чистом клоне `:app:assembleDebug` падает на отсутствующей зависимости — это подтверждается
тем, что файл, на который ссылается `core/build.gradle.kts`, физически отсутствует и **не** является
LFS-указателем (его нет вообще).

**Правки.**
1. Выбрать политику и записать её в `BUILD_INSTRUCTIONS.md`: aar **в репозитории через LFS** (паллиатив,
   см. «Риск»), сборка — `SOURCE_CODE/core/server/mobile/phantomcore/build.ps1` (существует; карточка
   называла несуществующий `core/gomobile/build.ps1`) → `mobile/app/libs/phantomcore.aar` +
   `phantomcore.aar.sha256`.
2. `SOURCE_CODE/mobile/.gitignore:7` — убрать строку `app/libs/*.aar` (оставить остальные правила файла).
   `SOURCE_CODE/mobile/app/libs/.gitignore` **не трогать**: он прикрывает `phantomcore-sources.jar`, который
   в репозиторий не нужен.
3. `BUILD_INSTRUCTIONS.md:52` — заменить «уже включён» на точную инструкцию сборки aar и требования
   (`gomobile bind`, NDK, Go) + строку о том, что файл тянется через `git lfs pull` (V-D06).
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

**Что проверено.** `SOURCE_CODE/pc/cmake/myproto.cmake:3`:
`spb_protobuf_generate_cpp(PROTO_SRCS PROTO_HDRS core/server/gen/libcore.proto)`; файл включается из
`pc/CMakeLists.txt:79`, а `spb_protobuf_generate` резолвит путь через
`get_filename_component(... ABSOLUTE)` (`3rdparty/simple-protobuf/cmake/spb_protobuf.cmake:85-86`), то есть
относительно `CMAKE_CURRENT_SOURCE_DIR` = `SOURCE_CODE/pc`. Реальный `.proto` — один во всём репозитории:
`SOURCE_CODE/core/server/gen/libcore.proto` (импортов у него нет). Значит ищется
`pc/core/server/gen/libcore.proto` (такого пути нет), которого не существует.

**Причина.** Уточнение против карточки: конфигурация CMake, скорее всего, **не** падает — `ABSOLUTE` на
несуществующем пути возвращает строку, а не ошибку. Отказ наступает на сборке: `add_library(myproto STATIC
${PROTO_SRCS} ${PROTO_HDRS})` получает имена, которые никто не создаст, а `DEPENDS ${_abs_file}` указывает на
отсутствующий файл — protoc-правило не может быть выполнено («No rule to make target … libcore.proto»).
Формулировка важна для бюджета W0: это не «конфигурация сломана», а «сборка не стартует», и проверять надо
`cmake --build`, а не только `cmake -S`.

**Правки.**
1. `myproto.cmake:3` — `${CMAKE_CURRENT_SOURCE_DIR}/../core/server/gen/libcore.proto` (якорь на
   `CMAKE_CURRENT_SOURCE_DIR`, а не голый `../`: при `add_subdirectory`/`include` из другого каталога
   относительный путь снова поедет).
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

**Тест.** CI-джоб `no-lfs-pointers` (проверка указателей в рабочем дереве) и `ci:clean-build`, который
делает `git lfs pull` сам; шага «клон → запуск руками» в приёмке нет.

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

## V-D08 · Отчёты и спеки противоречат сами себе и коду
`L (info)` · волна **W6** · оценка **S** · зависит от: V-D07 (общий джоб `docs-paths`)

**Причина.** Каталог `KNOWLEDGE_AND_MEMORY/AUDIT_REPORTS/` (в плане раньше значился как `AUDIT_REPORTS/` —
путь неверный, такого каталога в корне нет). В нём три проверяемых расхождения:

1. `summary.md:7` (п. 2) перечисляет утечку `openReaders` как находку, а `concurrency.md:11-17` §2 помечает её
   **Refuted** — и код на стороне отчёта: в `Database.h:182-190` `openReaders.fetch_add(1)` стоит **после**
   создания `SQLite::Statement` и **до** `bindArgs`, но `StatementPtr` (`:187`) уже владеет указателем, так что
   `StatementReleaser` вернёт счётчик при любом исключении. Читатель summary получает ложную картину.
2. `summary.md:8` (п. 3) называет механизм `std::thread`, тогда как `concurrency.md:21-25` §3 говорит
   `runOnNewThread`/`QThread` — и это верно (`ProfilesRepo.cpp:753`). Номер строки в самой §3
   (`ProfilesRepo.cpp` «lines 546, 593») устарел: `SaveTraffic` — `:699`, `SaveBatch` — `:752-754`.
3. `DOCUMENTATION/BUNDLE_SPEC_V1.md:6` ссылается на пример `docs/mobile/fixtures/bundle-v1.json`, которого в
   репозитории нет (нет и каталога `docs/`). Спека при этом — источник истины для W1/W2.

**Правки.**
1. `summary.md` — п. 2 переписать как «опровергнуто» со ссылкой на `concurrency.md` §2; в п. 3 заменить
   `std::thread` на `QThread`/`runOnNewThread` и указать `ProfilesRepo.cpp:699,753`.
2. `concurrency.md` §3 — обновить ссылки на строки (`:699`, `:753`).
3. `BUNDLE_SPEC_V1.md:6` — ссылку на несуществующий файл заменить на реальный путь корпуса
   (`testdata/bundle/bundle-v1.json` на обеих сторонах), файл создаётся вместе с D1.
4. В шапку каждого отчёта — коммит и дату, на которых он сделан; ссылки на строки без такого штампа считать
   недействительными (иначе они устаревают молча).
5. CI-джоб `docs-line-refs` — извлекает `файл:строка` из `*.md` и проверяет, что файл существует и в нём есть
   эта строка. Это ровно тот скрипт, которым проверялся этот план: 270 ссылок, 0 за пределами файла.

**Код.** Документы + `ci/check_line_refs.py` (~40 строк: обход `*.md`, регулярка `файл:строка`, индекс по
`basename`, сверка с длиной файла).

**Совместимость.** Кода не касается; отчёты становятся проверяемыми, а не «историческими».

**Тест.** CI-джоб `docs-line-refs` на текущем дереве (после правок — зелёный). Известное ограничение:
проверяется существование строки, а не её смысл, поэтому пункт 4 (штамп коммита) остаётся обязательным.

**Риск.** Низкий: скрипт может шуметь на исторических отчётах — поэтому он проверяет только документы с
актуальным штампом.

---

## Сводка

| ID | Волна | Оценка | Зависит от | Основная точка правки |
|---|---|---|---|---|
| V-D01 | W0 | M | — | `core/.gitignore:7-8`, `core/server/gen/libcore.proto:4`, `core/server/go.mod:1`, `server/gen/libcore.pb.go` |
| V-D02 | W0 | M | V-D01 | `mobile/.gitignore:7`, `mobile/app/libs/.gitignore`, `mobile/core/build.gradle.kts:18`, `BUILD_INSTRUCTIONS.md:52`, `core/server/mobile/phantomcore/build.ps1` |
| V-D03 | W0 | S | — | `BUILD_INSTRUCTIONS.md:14,49`, CI `setup-go` |
| V-D04 | W0 | S | — | `pc/cmake/myproto.cmake:3`, `pc/CMakeLists.txt:79`, `3rdparty/simple-protobuf/cmake/spb_protobuf.cmake` |
| V-D05 | W0 | M | — | `mobile/app/build.gradle.kts:16-17`, `version.properties` (новый) |
| V-D06 | W0 | S | V-D02 | `README.md`, `BUILD_INSTRUCTIONS.md`, CI `no-lfs-pointers` |
| V-D07 | W6 | S | — | `mobile/AGENTS.md`, `BUGFIX_CASE_STUDIES.md:58` |
| V-D08 | W6 | S | V-D07 | `KNOWLEDGE_AND_MEMORY/AUDIT_REPORTS/{summary,concurrency}.md`, `BUNDLE_SPEC_V1.md:6`, `ci/check_line_refs.py` |

**Порядок:** V-D01 → V-D04 (сначала ядро собирается) → V-D02 → V-D06 (aar + LFS) → V-D03, V-D05 (версии и
подпись) → V-D07, V-D08 (документы, W6).

**Гейт:** `ci:clean-build` (пк + телефон + ядро), `ci:proto-up-to-date`, `ci:aar-verify`,
`ci:no-lfs-pointers`, `ci:docs-paths`, `ci:docs-line-refs`.
