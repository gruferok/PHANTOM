<#
.SYNOPSIS
    Пересобирает ThemeGallery и снимает свежий mobile/app/build/outputs/gallery.png.

.DESCRIPTION
    gradlew.bat :app:connectedDebugAndroidTest сам ставит debug- и androidTest-APK,
    гоняет тесты и сразу же удаляет оба APK с устройства — до того, как можно
    вытащить снимок из app-specific external files (там ThemeGalleryTest
    сохраняет gallery.png через captureToImage()). Поэтому этот скрипт ставит
    APK вручную (adb install -r, не удаляются после запуска), гоняет только
    ThemeGalleryTest через `adb shell am instrument`, тянет файл и кладёт его
    в build/outputs и, опционально, в папку задачи sdd.

.PARAMETER Serial
    Серийник устройства/эмулятора (`adb -s <serial>`). Если не задан — берётся
    единственное подключённое устройство (adb сам ругнётся, если их несколько).

.PARAMETER SddCopyPath
    Куда дополнительно скопировать снимок — контроллер ждёт его в папке задачи
    sdd, чтобы показать пользователю. Пусто ("") — копию не делать.

.PARAMETER SkipBuild
    Не пересобирать APK — использовать то, что уже лежит в
    app/build/outputs/apk/{debug,androidTest/debug}. Полезно, если только что
    собирали сами и не хотите ждать Gradle второй раз.

.EXAMPLE
    powershell -File mobile\tools\gallery-screenshot.ps1

.EXAMPLE
    powershell -File mobile\tools\gallery-screenshot.ps1 -Serial emulator-5554 -SkipBuild
#>

param(
    [string]$Serial = "",
    [string]$SddCopyPath = "$PSScriptRoot\..\..\.superpowers\sdd\2026-09-23-phantom-mobile\gallery.png",
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"

$MobileDir = Resolve-Path "$PSScriptRoot\.."
$Gradlew = Join-Path $MobileDir "gradlew.bat"

if (-not $env:LOCALAPPDATA) { throw "LOCALAPPDATA is not set — cannot find the Android SDK." }
$Sdk = Join-Path $env:LOCALAPPDATA "Android\Sdk"
$AdbExe = Join-Path $Sdk "platform-tools\adb.exe"
if (-not (Test-Path $AdbExe)) { throw "adb.exe not found at $AdbExe" }

$AppApk = Join-Path $MobileDir "app\build\outputs\apk\debug\app-debug.apk"
$TestApk = Join-Path $MobileDir "app\build\outputs\apk\androidTest\debug\app-debug-androidTest.apk"

$PackageId = "app.phantom.mobile"
$TestPackageId = "$PackageId.test"
$Runner = "androidx.test.runner.AndroidJUnitRunner"
$TestClass = "$PackageId.ui.theme.ThemeGalleryTest"
$DeviceScreenshot = "/storage/emulated/0/Android/data/$PackageId/files/gallery.png"
$OutputPng = Join-Path $MobileDir "app\build\outputs\gallery.png"

function Invoke-Adb {
    # Один явный параметр-массив, а не ValueFromRemainingArguments: иначе
    # PowerShell пытается сопоставить однобуквенные токены вроде "-w" (флаг
    # `am instrument -w`) с общими параметрами функции (-WarningAction и
    # т.п.) и падает с "parameter name 'w' is ambiguous".
    param([Parameter(Mandatory = $true)][string[]]$ArgList)
    if ($Serial) {
        & $AdbExe -s $Serial @ArgList
    } else {
        & $AdbExe @ArgList
    }
    if ($LASTEXITCODE -ne 0) {
        throw "adb $($ArgList -join ' ') failed with exit code $LASTEXITCODE"
    }
}

if (-not $SkipBuild) {
    Write-Host "== 1/5: building debug + androidTest APKs =="
    & $Gradlew -p $MobileDir ":app:assembleDebug" ":app:assembleDebugAndroidTest" --console=plain
    if ($LASTEXITCODE -ne 0) { throw "gradlew assemble failed with exit code $LASTEXITCODE" }
} else {
    Write-Host "== 1/5: skipped (using already-built APKs) =="
}

if (-not (Test-Path $AppApk)) { throw "missing $AppApk — run without -SkipBuild first" }
if (-not (Test-Path $TestApk)) { throw "missing $TestApk — run without -SkipBuild first" }

Write-Host "== 2/5: installing APKs (kept installed on purpose) =="
Invoke-Adb -ArgList @("install", "-r", $AppApk)
Invoke-Adb -ArgList @("install", "-r", $TestApk)

Write-Host "== 3/5: running ThemeGalleryTest via am instrument =="
Invoke-Adb -ArgList @("shell", "am", "instrument", "-w", "-e", "class", $TestClass, "$TestPackageId/$Runner")

Write-Host "== 4/5: pulling gallery.png off the device =="
New-Item -ItemType Directory -Force -Path (Split-Path $OutputPng) | Out-Null
Invoke-Adb -ArgList @("pull", $DeviceScreenshot, $OutputPng)

if ($SddCopyPath) {
    Write-Host "== 5/5: copying screenshot to $SddCopyPath =="
    New-Item -ItemType Directory -Force -Path (Split-Path $SddCopyPath) | Out-Null
    Copy-Item -Force $OutputPng $SddCopyPath
} else {
    Write-Host "== 5/5: skipped (SddCopyPath is empty) =="
}

Write-Host "Done: $OutputPng"
