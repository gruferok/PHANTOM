$ErrorActionPreference = 'Stop'
# A build node sets these itself (its SDK is not under LOCALAPPDATA); the defaults are this PC's.
if (-not $env:ANDROID_HOME) { $env:ANDROID_HOME = "$env:LOCALAPPDATA\Android\Sdk" }
if (-not $env:ANDROID_NDK_HOME) { $env:ANDROID_NDK_HOME = "$env:ANDROID_HOME\ndk\30.0.14904198" }
$root = Resolve-Path "$PSScriptRoot\..\..\..\.."
$out = Join-Path $root 'mobile\app\libs\phantomcore.aar'
New-Item -ItemType Directory -Force (Split-Path $out) | Out-Null
# Native commands do not throw on failure; stop on the first one that fails.
function Invoke-Checked([scriptblock]$command) {
  & $command
  if ($LASTEXITCODE -ne 0) { throw "failed ($LASTEXITCODE): $command" }
}
Push-Location (Join-Path $root 'core\server')
try {
  # No @version: run inside core/server, the tools resolve to the x/mobile that
  # go.mod pins, so gomobile, gobind and the bind package always match.
  Invoke-Checked { go install golang.org/x/mobile/cmd/gomobile }
  # Where go install put it: GOPATH\bin (the first entry), %USERPROFILE%\go\bin when GOPATH is unset.
  $gomobile = Join-Path ((go env GOPATH) -split ';')[0] 'bin\gomobile.exe'
  Invoke-Checked { & $gomobile init }
  # After init, which reinstalls gobind@latest; bind runs the gobind on PATH.
  Invoke-Checked { go install golang.org/x/mobile/cmd/gobind }
  $tags = 'with_gvisor,with_quic,with_wireguard,with_utls,with_clash_api,badlinkname,tfogo_checklinkname0'
  Invoke-Checked {
    & $gomobile bind -v -o $out -javapkg app.phantom.core `
        -target android/arm64,android/arm,android/amd64 -androidapi 26 -tags $tags `
        -trimpath -ldflags '-s -w -checklinkname=0' ./mobile/phantomcore
  }
} finally { Pop-Location }
