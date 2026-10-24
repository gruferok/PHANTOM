<#
.SYNOPSIS
    Regenerates mobile/config/src/main/resources/srslist.json (task 6 step 1,
    spec 7.3): rule-set name -> download URL.

.DESCRIPTION
    srslist.h is a generated C++ header: a std::array of {"name", "url"}
    pairs. This script extracts every pair with a regex and writes a flat
    JSON object {name: url, ...} as UTF-8 *without* a BOM.

    Source, in order of preference:
      1. -SourcePath, if given (read as-is, no network).
      2. -SourceUrl (default: the throneproj/routeprofiles rule-set branch).
      3. -LocalFallback, if the download fails - read-only, never written to.

.PARAMETER SourcePath
    Local srslist.h to read directly, skipping the download attempt.

.PARAMETER SourceUrl
    URL to download srslist.h from when -SourcePath is not given.

.PARAMETER LocalFallback
    Local srslist.h to fall back to when the download fails. Read-only.

.PARAMETER OutFile
    Where to write the resulting JSON. Defaults to
    mobile/config/src/main/resources/srslist.json relative to this script.
#>
[CmdletBinding()]
param(
    [string]$SourcePath,
    [string]$SourceUrl = 'https://raw.githubusercontent.com/throneproj/routeprofiles/rule-set/srslist.h',
    [string]$LocalFallback = 'C:\WORKS\PHANTOM\build-fix4\srslist.h',
    [string]$OutFile
)

$ErrorActionPreference = 'Stop'

# $PSScriptRoot is not populated yet while [CmdletBinding()] param defaults are
# evaluated (Windows PowerShell 5.1) - compute this default here instead.
if (-not $OutFile) {
    $OutFile = Join-Path $PSScriptRoot '..\config\src\main\resources\srslist.json'
}

function Get-SrsListText {
    param([string]$SourcePath, [string]$SourceUrl, [string]$LocalFallback)

    if ($SourcePath) {
        Write-Verbose "Reading $SourcePath"
        return Get-Content -Raw -LiteralPath $SourcePath
    }

    try {
        Write-Verbose "Downloading $SourceUrl"
        return (Invoke-WebRequest -Uri $SourceUrl -UseBasicParsing).Content
    } catch {
        Write-Warning "Download failed ($($_.Exception.Message)); falling back to $LocalFallback (read-only)"
        return Get-Content -Raw -LiteralPath $LocalFallback
    }
}

$text = Get-SrsListText -SourcePath $SourcePath -SourceUrl $SourceUrl -LocalFallback $LocalFallback

$pairs = [ordered]@{}
foreach ($m in [regex]::Matches($text, '\{"([^"]+)",\s*"([^"]+)"\}')) {
    $pairs[$m.Groups[1].Value] = $m.Groups[2].Value
}

if ($pairs.Count -le 2000) {
    throw "Expected more than 2000 rule-set entries, got $($pairs.Count) - source may be truncated or the regex no longer matches."
}

$expectedGeoipRu = 'https://raw.githubusercontent.com/MetaCubeX/meta-rules-dat/sing/geo/geoip/ru.srs'
if ($pairs['geoip-ru'] -ne $expectedGeoipRu) {
    throw "geoip-ru resolved to '$($pairs['geoip-ru'])', expected '$expectedGeoipRu'"
}

$json = $pairs | ConvertTo-Json -Depth 2

$resolvedOut = [System.IO.Path]::GetFullPath($OutFile)
New-Item -ItemType Directory -Force -Path (Split-Path $resolvedOut) | Out-Null
[System.IO.File]::WriteAllText($resolvedOut, $json, [System.Text.UTF8Encoding]::new($false))

Write-Host "Wrote $($pairs.Count) rule-sets to $resolvedOut"
