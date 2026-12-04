[CmdletBinding()]
param(
    [string]$QtPrefix = $env:QT_PREFIX,
    [ValidateSet("RelWithDebInfo", "Release", "Debug")]
    [string]$BuildType = "RelWithDebInfo",
    [string]$Version = $(if ($env:INPUT_VERSION) { $env:INPUT_VERSION } else { "1.0.5" }),
    [string]$DistDir = "",
    [switch]$UnityBuild,
    [switch]$RunTests,
    [switch]$Clean
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$PcDir = Join-Path $RepoRoot "SOURCE_CODE\pc"
$BuildDir = Join-Path $PcDir "build\win-msvc"
if ([string]::IsNullOrWhiteSpace($DistDir)) {
    $DistDir = Join-Path $RepoRoot "PC_CLEAN_BUILD"
}
New-Item -ItemType Directory -Force -Path $DistDir | Out-Null

function Import-VsDevEnv {
    if (Get-Command cl.exe -ErrorAction SilentlyContinue) {
        return
    }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) {
        throw "MSVC compiler not in PATH and vswhere.exe not found. Install Visual Studio 2022 C++ Build Tools or run inside x64 Native Tools Command Prompt."
    }
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vsPath) {
        throw "Visual Studio 2022 C++ toolchain (VC.Tools.x86.x64) not found."
    }
    $devCmd = Join-Path $vsPath "Common7\Tools\VsDevCmd.bat"
    if (-not (Test-Path $devCmd)) {
        throw "VsDevCmd.bat not found at $devCmd"
    }
    Write-Host "[pc] Importing MSVC environment from $devCmd"
    $tmpBat = Join-Path ([System.IO.Path]::GetTempPath()) ("phantom_vsdev_{0}.cmd" -f [guid]::NewGuid().ToString("N"))
    try {
        Set-Content -Path $tmpBat -Encoding ASCII -Value "@echo off`r`ncall `"$devCmd`" -arch=amd64 -host_arch=amd64 >nul`r`nset"
        $envLines = & cmd.exe /c $tmpBat
        if ($LASTEXITCODE -ne 0) {
            throw "VsDevCmd.bat failed with exit code $LASTEXITCODE"
        }
        foreach ($line in $envLines) {
            $eq = $line.IndexOf('=')
            if ($eq -gt 0) {
                $name = $line.Substring(0, $eq)
                $val = $line.Substring($eq + 1)
                [System.Environment]::SetEnvironmentVariable($name, $val, "Process")
            }
        }
    }
    finally {
        Remove-Item -Path $tmpBat -Force -ErrorAction SilentlyContinue
    }
}

function Resolve-QtPrefix([string]$Hint) {
    if (-not [string]::IsNullOrWhiteSpace($Hint) -and (Test-Path (Join-Path $Hint "lib\cmake\Qt6\Qt6Config.cmake"))) {
        return ($Hint -replace '\\', '/')
    }
    $candidates = @()
    if (Test-Path "C:\Qt") {
        $candidates += Get-ChildItem "C:\Qt" -Directory -ErrorAction SilentlyContinue |
            Sort-Object Name -Descending |
            ForEach-Object {
                @(
                    (Join-Path $_.FullName "msvc2022_64_static"),
                    (Join-Path $_.FullName "msvc2022_64"),
                    (Join-Path $_.FullName "msvc2019_64_static"),
                    (Join-Path $_.FullName "msvc2019_64")
                )
            }
    }
    foreach ($c in $candidates) {
        if (Test-Path (Join-Path $c "lib\cmake\Qt6\Qt6Config.cmake")) {
            return ($c -replace '\\', '/')
        }
    }
    throw "Qt6 installation not found. Pass -QtPrefix 'C:\Qt\6.11.0\msvc2022_64' or set QT_PREFIX."
}

Import-VsDevEnv

foreach ($tool in @("cmake", "ninja")) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        throw "Required build tool '$tool' not found in PATH."
    }
}

$ResolvedQt = Resolve-QtPrefix $QtPrefix
Write-Host "[pc] Using Qt6: $ResolvedQt"

if ($Clean -and (Test-Path $BuildDir)) {
    Remove-Item -Recurse -Force $BuildDir
}

$env:INPUT_VERSION = $Version
$unityFlag = if ($UnityBuild) { "ON" } else { "OFF" }
$testsFlag = if ($RunTests) { "ON" } else { "OFF" }

Write-Host "[pc] Configuring CMake ($BuildType, Unity=$unityFlag, Tests=$testsFlag)..."
& cmake -S $PcDir -B $BuildDir -G "Ninja" `
    "-DCMAKE_BUILD_TYPE=$BuildType" `
    "-DCMAKE_PREFIX_PATH=$ResolvedQt" `
    "-DPHANTOM_UNITY_BUILD=$unityFlag" `
    "-DPHANTOM_BUILD_TESTS=$testsFlag"
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)" }

Write-Host "[pc] Building PHANTOM.exe (target Throne)..."
& cmake --build $BuildDir --target Throne --parallel
if ($LASTEXITCODE -ne 0) { throw "Build Throne failed ($LASTEXITCODE)" }

$BuiltExe = Join-Path $BuildDir "PHANTOM.exe"
if (-not (Test-Path $BuiltExe)) {
    throw "PHANTOM.exe was not produced at $BuiltExe"
}

$DestExe = Join-Path $DistDir "PHANTOM.exe"
Copy-Item -Force $BuiltExe $DestExe
Write-Host "[pc] Copied $DestExe ($([Math]::Round((Get-Item $DestExe).Length / 1MB, 2)) MB)"

# Copy generated *.qm translations alongside executable
Get-ChildItem $BuildDir -Filter "*.qm" -ErrorAction SilentlyContinue | ForEach-Object {
    Copy-Item -Force $_.FullName (Join-Path $DistDir $_.Name)
}

# Deploy Qt DLLs automatically if using shared (dynamic) Qt
$QtCoreDll = Join-Path ($ResolvedQt -replace '/', '\') "bin\Qt6Core.dll"
$Windeployqt = Join-Path ($ResolvedQt -replace '/', '\') "bin\windeployqt.exe"
if ((Test-Path $QtCoreDll) -and (Test-Path $Windeployqt)) {
    Write-Host "[pc] Dynamic Qt detected -> running windeployqt.exe..."
    & $Windeployqt --release --no-translations --no-opengl-sw $DestExe
    if ($LASTEXITCODE -ne 0) { throw "windeployqt failed ($LASTEXITCODE)" }
}

if ($RunTests) {
    Write-Host "[pc] Building and running CTest suite..."
    & cmake --build $BuildDir --parallel
    if ($LASTEXITCODE -ne 0) { throw "Test targets build failed ($LASTEXITCODE)" }
    & ctest --test-dir $BuildDir --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "CTest failed ($LASTEXITCODE)" }
}
