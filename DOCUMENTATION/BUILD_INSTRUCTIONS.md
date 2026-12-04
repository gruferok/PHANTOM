# Инструкция по сборке PHANTOM с нуля (полная версия со всеми протоколами)

Данное руководство описывает чистую сборку **всех компонентов PHANTOM** с нуля:
- **Десктопного ядра `PhantomCore`** (Go 1.26+, Xray-core + форк `sing-box` со **всеми поддерживаемыми протоколами**, `phantom_fork_rules` для hot-swap маршрутизации, gVisor TUN, uTLS/REALITY, QUIC/Hysteria2/TUIC/Juicity, WireGuard, Tailscale, NaiveProxy, OpenVPN/OpenConnect, Cloudflared, Clash/V2Ray API).
- **Десктопного GUI-клиента `PHANTOM`** (C++20, Qt 6.8–6.11, CMake 3.25+, Ninja).
- **Мобильного клиента Android** (`phantomcore.aar` + APK).

---

## 0. Быстрый старт (Windows 10/11 x64, 1 команда)

Если инструменты уже установлены (см. раздел 1), в корне репозитория достаточно выполнить:

```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_all_windows.ps1
```

Скрипт сам подхватит среду MSVC (`vswhere` + `VsDevCmd.bat`), проверит `geoip.dat` / `geosite.dat` (скачает при необходимости через `-FetchGeoAssets`), соберёт **`PhantomCore.exe`** со всеми протоколами, соберёт **`PHANTOM.exe`**, при динамической Qt автоматически выполнит `windeployqt` и разложит готовую сборку в `PC_CLEAN_BUILD/`.

Полезные флаги:
```powershell
# Полная сборка + скачивание актуальных geoip.dat/geosite.dat + libcronet.dll (для NaiveProxy) + прогон всех C++/Go тестов
powershell -ExecutionPolicy Bypass -File scripts/build_all_windows.ps1 -FetchGeoAssets -FetchCronet -RunTests
```

---

## 1. Подготовка окружения с нуля

### 1.1. Windows 10/11 (x64)

1. **Git и Git LFS** (обязательно с LFS, иначе `PC_CLEAN_BUILD/geoip.dat` и `geosite.dat` останутся 133-байтными файлами-указателями):
   ```powershell
   winget install Git.Git GitHub.GitLFS
   git lfs install
   ```
2. **Go 1.26+** (требуется согласно `SOURCE_CODE/core/server/go.mod`):
   ```powershell
   winget install GoLang.Go
   ```
   Проверьте: `go version` (должно быть `go1.26` или выше).
3. **Visual Studio 2022** (или **Build Tools for Visual Studio 2022**) с рабочей нагрузкой **«Разработка классических приложений на C++»** (MSVC v143 x64/x86, Windows 10/11 SDK) + **CMake 3.25+** + **Ninja**:
   ```powershell
   winget install Kitware.CMake Ninja-build.Ninja
   ```
4. **Qt 6.11.x (или 6.8–6.11)** с компонентами:
   - `MSVC 2022 64-bit` (или ваша статическая сборка `msvc2022_64_static`)
   - `Qt Linguist Tools` (нужен для сборки `.ts -> .qm` переводов)
   > Укажите путь через переменную окружения `QT_PREFIX` (например, `C:\Qt\6.11.0\msvc2022_64` или `C:\Qt\6.11.0\msvc2022_64_static`), либо передавайте `-QtPrefix ...` скриптам.
5. **Что ставить НЕ нужно:**
   - Внешний C++ `protobuf`/`grpc` не требуется: `SOURCE_CODE/pc/3rdparty/simple-protobuf` генерирует биндинги прямо при сборке CMake из `SOURCE_CODE/core/server/gen/libcore.proto`.
   - `protoc` не требуется для обычной сборки: Go-файлы `core/server/gen/*.pb.go` уже сгенерированы в репозитории.

### 1.2. Linux (Ubuntu / Debian x64)

```bash
sudo apt update
sudo apt install -y git git-lfs build-essential cmake ninja-build pkg-config \
  qt6-base-dev qt6-tools-dev qt6-tools-dev-tools qt6-l10n-tools \
  libx11-dev libgl1-mesa-dev
git lfs install
```
Установите **Go 1.26+** с [go.dev/dl](https://go.dev/dl/) и проверьте `go version`.

---

## 2. Клонирование, LFS и применение патчей

```bash
git clone https://github.com/gruferok/PHANTOM.git
cd PHANTOM
git lfs pull

# (Опционально) Применить патчи, если они ещё не влиты в ветку:
git apply phantom-pc-fixes.patch
git apply phantom-build-docs-scripts.patch
```

---

## 3. Сборка ядра `PhantomCore` (полная версия со всеми протоколами)

### 3.1. Какие теги включают ВСЕ протоколы

Ядро объединяет **Xray-core** (`github.com/xtls/xray-core/main/distro/all` — VLESS Vision/XHTTP/Reality, VMess, Trojan и др.) и **форк `sing-box`** (`SOURCE_CODE/core/third_party/sing-box`).

Без флагов `-tags` в `sing-box` собираются заглушки (`*_stub.go`), отключающие QUIC/Hysteria2/TUIC, uTLS/REALITY, WireGuard, gVisor TUN, Tailscale и т.д. Для **максимальной полной версии** используются следующие теги:

```text
with_gvisor,with_quic,with_dhcp,with_wireguard,with_utls,with_acme,with_clash_api,with_tailscale,with_ccm,with_ocm,with_cloudflared,with_naive_outbound,with_purego,with_usbip,with_openvpn,with_openconnect,with_grpc,with_v2ray_api,badlinkname,tfogo_checklinkname0,phantom_fork_rules
```

Что именно включает каждый блок тегов:
- **База (всегда активны):** VLESS, VMess, Trojan, Shadowsocks, Snell, SSH, Tor, ShadowTLS, AnyTLS, Mieru, TrustTunnel, HTTP/SOCKS/Mixed/Redirect/TProxy/TUN, полный стек **Xray-core**.
- **`with_quic`:** Hysteria, Hysteria2, TUIC, Juicity, DNS over QUIC / HTTP3.
- **`with_utls`:** uTLS-отпечатки TLS и клиент/сервер **REALITY**.
- **`with_gvisor`:** стек gVisor для TUN-интерфейса (также требуется для Tailscale).
- **`with_wireguard`:** WireGuard endpoint/туннель.
- **`with_naive_outbound,with_purego`:** исходящие прокси **NaiveProxy** в режиме `CGO_ENABLED=0` без компиляции Chromium. Для запуска именно узлов NaiveProxy положите `libcronet.dll` (Windows) / `libcronet.so` (Linux) из [sagernet/cronet-go](https://github.com/sagernet/cronet-go/releases) рядом с `PhantomCore` (скрипт поддерживает флаг `-FetchCronet` / `--fetch-cronet`).
- **`with_tailscale,with_openvpn,with_openconnect,with_cloudflared,with_dhcp,with_acme,with_usbip,with_ccm,with_ocm`:** все дополнительные транспорты, сертификаты и сервисы `sing-box`.
- **`with_grpc`:** полный стандартный V2Ray gRPC-транспорт (`v2raygrpc`) поверх `v2raygrpclite`.
- **`with_clash_api,with_v2ray_api`:** живая статистика трафика, соединений и API.
- **`badlinkname,tfogo_checklinkname0` + `-checklinkname=0`:** обязательны для Go 1.26 (`badtls`, `kTLS` и низкоуровневые TLS-хуки).
- **`phantom_fork_rules`:** включает горячую замену правил маршрутизации и DNS (`Router.ReplaceRules`) из форка `sing-box` без сброса активных соединений.

> **Важно:** НЕ добавляйте теги `with_ech` или `with_reality_server`! В данной версии `sing-box` (1.13.x) они намеренно заблокированы файлами `ech_tag_stub.go` и `reality_stub.go` и ломают сборку (ECH встроен в Go stdlib, REALITY включён в `with_utls`). Встроенный Tor (`with_embedded_tor`) требует `CGO_ENABLED=1` и нативную сборку `tor`; без этого тега outbound `tor` всё равно доступен через внешний бинарник `tor`.

### 3.2. Обязательные флаги линковщика (`LDFLAGS`)

```text
-s -w -buildid= -X runtime.godebugDefault=multipathtcp=0,tlssha1=1,tlsunsafeekm=1 -checklinkname=0
```

### 3.3. Ручная сборка ядра (или через скрипт)

**Windows PowerShell:**
```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_core.ps1 -RunVet
```

Либо вручную в `SOURCE_CODE/core/server`:
```powershell
$env:CGO_ENABLED = "0"
$TAGS = "with_gvisor,with_quic,with_dhcp,with_wireguard,with_utls,with_acme,with_clash_api,with_tailscale,with_ccm,with_ocm,with_cloudflared,with_naive_outbound,with_purego,with_usbip,with_openvpn,with_openconnect,with_grpc,with_v2ray_api,badlinkname,tfogo_checklinkname0,phantom_fork_rules"
$LDFLAGS = "-s -w -buildid= -X runtime.godebugDefault=multipathtcp=0,tlssha1=1,tlsunsafeekm=1 -checklinkname=0"
go build -v -trimpath -tags $TAGS -ldflags $LDFLAGS -o ../../../PC_CLEAN_BUILD/PhantomCore.exe .
```

**Linux / macOS:**
```bash
./scripts/build_core.sh
```

### 3.4. Перегенерация Protobuf (только при изменении `libcore.proto`)

Если вы НЕ меняли `SOURCE_CODE/core/server/gen/libcore.proto`, этот шаг не нужен. Если меняли:
```bash
go install google.golang.org/protobuf/cmd/protoc-gen-go@v1.36.11
go install google.golang.org/grpc/cmd/protoc-gen-go-grpc@v1.6.2
cd SOURCE_CODE/core/server
make proto
make check
```

---

## 4. Сборка графического интерфейса `PHANTOM` (PC) и запуск тестов

### 4.1. Через скрипт (Windows)

```powershell
# Автопоиск Visual Studio + Qt6, сборка PHANTOM.exe, копирование в PC_CLEAN_BUILD/ и windeployqt (для shared Qt)
powershell -ExecutionPolicy Bypass -File scripts/build_pc.ps1 -QtPrefix "C:\Qt\6.11.0\msvc2022_64" -RunTests
```

### 4.2. Через CMake Presets вручную (из `x64 Native Tools Command Prompt for VS 2022` или Linux)

В `SOURCE_CODE/pc/CMakePresets.json` настроены готовые пресеты:
- `win-msvc-release` / `win-msvc-unity` / `win-msvc-tests`
- `linux-ninja-release` / `linux-ninja-tests`

Пример сборки на Windows:
```powershell
cd SOURCE_CODE/pc
$env:INPUT_VERSION = "1.0.5"
$env:QT_PREFIX = "C:/Qt/6.11.0/msvc2022_64_static"   # или msvc2022_64
cmake --preset win-msvc-release
cmake --build build/win-msvc-release --target Throne
copy build/win-msvc-release/PHANTOM.exe ../../PC_CLEAN_BUILD/PHANTOM.exe
```

Если Qt у вас **динамический** (`msvc2022_64`, а не `_static`), обязательно разверните рядом с `PHANTOM.exe` рантайм Qt:
```powershell
& "$env:QT_PREFIX/bin/windeployqt.exe" --release --no-translations ../../PC_CLEAN_BUILD/PHANTOM.exe
```

### 4.3. Запуск модульных тестов PC и Core

```powershell
# Тесты Go-ядра
cd SOURCE_CODE/core/server
go test -tags $TAGS -ldflags "-checklinkname=0" ./...

# Тесты C++ / Qt6 (включая PortAllocatorTest, MarkerFilterTest, TestCheckpointTest, SchedulePolicyTest)
cd ../../pc
cmake --preset win-msvc-tests
cmake --build build/win-msvc-tests
ctest --preset win-msvc-tests --output-on-failure
```

### 4.4. Быстрая сборка и проверка на Linux

```bash
./scripts/build_all_linux.sh --run-tests
```
Готовые бинарники и конфиги попадут в `PC_CLEAN_BUILD_LINUX/`.

---

## 5. Сборка мобильной версии (Android)

- **Окружение:** JDK 21, Android SDK (API 34–36), Android NDK `r25c+` (в `SOURCE_CODE/core/server/mobile/phantomcore/build.ps1` по умолчанию задан `30.0.14904198`, можно переопределить через `$env:ANDROID_NDK_HOME`), Go 1.26+.
- **Пересборка `phantomcore.aar`** (только при правках Go-кода, готовый `.aar` уже лежит в `SOURCE_CODE/mobile/app/libs/`):
  ```powershell
  powershell -File SOURCE_CODE/core/server/mobile/phantomcore/build.ps1 > build.log 2>&1
  ```
- **Сборка APK:**
  ```bash
  cd SOURCE_CODE/mobile
  ./gradlew test
  ./gradlew :app:assembleRelease
  ```
  APK появятся в `SOURCE_CODE/mobile/app/build/outputs/apk/release/`.

---

## 6. Частые ошибки при сборке с нуля

1. **`unknown revision` / `go:linkname must refer to declared function`:** забыт тег `badlinkname,tfogo_checklinkname0` или флаг `-ldflags="-checklinkname=0"`.
2. **`constant "Due to the migration to stdlib, the separate with_ech..."`:** убран устаревший тег `with_ech` или `with_reality_server` — они больше не нужны.
3. **В программе падают правила / `geoip.dat` не загружается:** в `PC_CLEAN_BUILD/` лежат 133-байтные Git LFS указатели вместо реальных баз. Выполните `git lfs pull` или запустите `scripts/build_all_windows.ps1 -FetchGeoAssets`.
4. **Программа при запуске не находит Qt DLL (`Qt6Core.dll was not found`):** вы собирали с динамическим Qt — запустите `windeployqt.exe --release PC_CLEAN_BUILD/PHANTOM.exe` (скрипт `scripts/build_pc.ps1` делает это сам).
5. **CMake не видит компилятор (`CMAKE_CXX_COMPILER not found`):** запускайте `scripts/build_pc.ps1` (он сам подключает VS `VsDevCmd.bat`) или открывайте *x64 Native Tools Command Prompt for VS 2022*.
