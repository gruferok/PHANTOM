# Инструкции по сборке PHANTOM (Desktop и Mobile)

В этом документе содержатся пошаговые инструкции по сборке всех компонентов проекта PHANTOM из исходного кода.

---

## 1. Сборка десктопной версии (Windows x64)

### 1.1. Необходимое окружение
- **Операционная система:** Windows 10/11 (x64)
- **Компилятор C++:** Microsoft Visual C++ (MSVC v143 / Visual Studio 2022) с поддержкой C++20
- **Система сборки:** CMake 3.25+ и Ninja
- **Фреймворк:** Qt 6.11.x (рекомендуется статическая сборка для исключения внешних DLL)
- **Компилятор Go:** Go 1.22+ (для сборки ядра `PhantomCore.exe`)

### 1.2. Сборка ядра `PhantomCore.exe`
```bash
cd SOURCE_CODE/core/server
go build -v -trimpath -ldflags "-s -w" -tags "with_gvisor,with_quic,with_dhcp,with_wireguard,with_shadowsocksr,with_ech,with_utls" -o ../../../PC_CLEAN_BUILD/PhantomCore.exe .
```

`protoc` для этого шага не нужен: Go-биндинги протокола (`core/server/gen/*.pb.go`) лежат в репозитории.
Если всё же понадобится их перегенерировать — см. раздел 1.2.1.

### 1.2.1. Генерация protobuf (только при правке `libcore.proto`)
Сгенерированные файлы **закоммичены**, потому что без них ядро не собирается вообще, а `protoc` не является
зависимостью Go-сборки. Трогать этот раздел нужно, только если менялся сам `gen/libcore.proto`.

Нужны `protoc` 3.21+ и два плагина:
```bash
go install google.golang.org/protobuf/cmd/protoc-gen-go@v1.36.11
go install google.golang.org/grpc/cmd/protoc-gen-go-grpc@v1.6.2
```

Затем из корня модуля (важно: пути в протоколе относительны именно ему):
```bash
cd SOURCE_CODE/core/server
make proto      # перегенерация gen/*.pb.go
make check      # перегенерация + провал, если результат отличается от закоммиченного
```

`make check` — замена CI-джобу «proto-up-to-date»: в репозитории нет CI, поэтому эта цель и есть проверка.
Версии плагинов закреплены в `Makefile`; `make versions` показывает, что установлено локально.

### 1.3. Сборка графического интерфейса `PHANTOM.exe`
```bash
cd SOURCE_CODE/pc
mkdir build && cd build

# Конфигурация CMake (быстрый цикл разработки с PHANTOM_UNITY_BUILD=OFF)
cmake -G "Ninja" \
      -DCMAKE_BUILD_TYPE=RelWithDebInfo \
      -DCMAKE_PREFIX_PATH="C:/Qt/6.11.0/msvc2022_64_static" \
      -DPHANTOM_UNITY_BUILD=OFF \
      ..

# Компиляция
ninja PHANTOM

# Скопировать полученный PHANTOM.exe в папку дистрибутива
cp PHANTOM.exe ../../../PC_CLEAN_BUILD/
```

---

## 2. Сборка мобильной версии (Android)

### 2.1. Необходимое окружение
- **JDK:** OpenJDK 21
- **Android SDK:** API Level 34–36, Build-Tools 34.0.0+
- **Android NDK:** r25c или новее (требуется только при пересборке `phantomcore.aar`)
- **Go + Gomobile:** Go 1.22+ (требуется только при модификации кода ядра Go)

### 2.2. Сборка нативного ядра `phantomcore.aar` (опционально)
*Примечание: готовый и протестированный файл `phantomcore.aar` уже включен в `SOURCE_CODE/mobile/app/libs/`. Выполняйте этот шаг только при изменении Go-кода.*

```powershell
# Внимание: в PowerShell 5.1 не используйте оператор '*>' из-за особенностей вывода gomobile
powershell.exe -File core/server/mobile/phantomcore/build.ps1 > build.log 2>&1
```

### 2.3. Сборка APK приложения
```bash
cd SOURCE_CODE/mobile

# Запуск модульных тестов JVM
./gradlew test

# Сборка отладочного APK (Debug)
./gradlew :app:assembleDebug

# Сборка релизного APK (Release)
./gradlew :app:assembleRelease
```
Собранные APK будут расположены в папке:
`SOURCE_CODE/mobile/app/build/outputs/apk/release/`
