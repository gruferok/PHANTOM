[CmdletBinding()]
param(
    [string]$QtPrefix = $env:QT_PREFIX,
    [ValidateSet("RelWithDebInfo", "Release", "Debug")]
    [string]$BuildType = "RelWithDebInfo",
    [string]$Version = $(if ($env:INPUT_VERSION) { $env:INPUT_VERSION } else { "1.0.5" }),
    [switch]$UnityBuild,
    [switch]$RunTests,
    [switch]$FetchGeoAssets,
    [switch]$FetchCronet,
    [switch]$Clean
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$DistDir = Join-Path $RepoRoot "PC_CLEAN_BUILD"
New-Item -ItemType Directory -Force -Path $DistDir | Out-Null

function Test-LfsPointer([string]$FilePath) {
    if (-not (Test-Path $FilePath)) { return $true }
    if ((Get-Item $FilePath).Length -gt 1024) { return $false }
    $head = Get-Content $FilePath -TotalCount 1 -ErrorAction SilentlyContinue
    return ($head -like "version https://git-lfs.github.com/spec/v1*")
}

$geoip = Join-Path $DistDir "geoip.dat"
$geosite = Join-Path $DistDir "geosite.dat"
if ((Test-LfsPointer $geoip) -or (Test-LfsPointer $geosite)) {
    Write-Host "[geo] Detected missing or Git LFS pointer geoip.dat / geosite.dat."
    if ($FetchGeoAssets) {
        $geoipUrl = "https://github.com/Loyalsoldier/v2ray-rules-dat/releases/latest/download/geoip.dat"
        $geositeUrl = "https://github.com/Loyalsoldier/v2ray-rules-dat/releases/latest/download/geosite.dat"
        Write-Host "[geo] Downloading geoip.dat..."
        Invoke-WebRequest -Uri $geoipUrl -OutFile $geoip -UseBasicParsing
        Write-Host "[geo] Downloading geosite.dat..."
        Invoke-WebRequest -Uri $geositeUrl -OutFile $geosite -UseBasicParsing
    } else {
        $gitLfs = Get-Command git-lfs -ErrorAction SilentlyContinue
        if ($gitLfs) {
            Write-Host "[geo] Running git lfs pull..."
            & git -C $RepoRoot lfs pull
        }
        if ((Test-LfsPointer $geoip) -or (Test-LfsPointer $geosite)) {
            Write-Warning "geoip.dat / geosite.dat in PC_CLEAN_BUILD are still LFS pointers! Run 'git lfs pull' or pass -FetchGeoAssets."
        }
    }
}

Write-Host "=== Step 1/2: Building PhantomCore.exe (all protocols) ==="
$coreParams = @{
    OutPath = (Join-Path $DistDir "PhantomCore.exe")
}
if ($RunTests) {
    $coreParams["RunVet"] = $true
    $coreParams["RunTests"] = $true
}
if ($FetchCronet) {
    $coreParams["FetchCronet"] = $true
}
& (Join-Path $PSScriptRoot "build_core.ps1") @coreParams

Write-Host "=== Step 2/2: Building PHANTOM.exe (Qt6 GUI) ==="
$pcParams = @{
    BuildType = $BuildType
    Version   = $Version
    DistDir   = $DistDir
}
if ($QtPrefix)   { $pcParams["QtPrefix"]   = $QtPrefix }
if ($UnityBuild) { $pcParams["UnityBuild"] = $true }
if ($RunTests)   { $pcParams["RunTests"]   = $true }
if ($Clean)      { $pcParams["Clean"]      = $true }
& (Join-Path $PSScriptRoot "build_pc.ps1") @pcParams

Write-Host ""
Write-Host "=== Build complete! Ready directory: $DistDir ==="
Get-ChildItem $DistDir | Select-Object Name, Length | Format-Table -AutoSize
