[CmdletBinding()]
param(
    [string]$OutPath = "",
    [ValidateSet("amd64", "arm64")]
    [string]$Arch = "amd64",
    [string]$Tags = "with_gvisor,with_quic,with_dhcp,with_wireguard,with_utls,with_acme,with_clash_api,with_tailscale,with_ccm,with_ocm,with_cloudflared,with_naive_outbound,with_purego,with_usbip,with_openvpn,with_openconnect,with_grpc,with_v2ray_api,badlinkname,tfogo_checklinkname0,phantom_fork_rules",
    [switch]$RunVet,
    [switch]$RunTests,
    [switch]$FetchCronet
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$CoreDir = Join-Path $RepoRoot "SOURCE_CODE\core\server"
if ([string]::IsNullOrWhiteSpace($OutPath)) {
    $OutPath = Join-Path $RepoRoot "PC_CLEAN_BUILD\PhantomCore.exe"
}
$OutDir = Split-Path -Parent $OutPath
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$goCmd = Get-Command go -ErrorAction SilentlyContinue
if (-not $goCmd) {
    throw "Go compiler not found in PATH. Install Go 1.26+ from https://go.dev/dl/"
}
Write-Host "[core] Using: $(& go version)"

$env:CGO_ENABLED = "0"
$env:GOOS = "windows"
$env:GOARCH = $Arch
$ldflags = "-s -w -buildid= -X runtime.godebugDefault=multipathtcp=0,tlssha1=1,tlsunsafeekm=1 -checklinkname=0"

Push-Location $CoreDir
try {
    if ($RunVet) {
        Write-Host "[core] Running go vet..."
        & go vet -tags $Tags ./...
        if ($LASTEXITCODE -ne 0) { throw "go vet failed with code $LASTEXITCODE" }
    }

    if ($RunTests) {
        Write-Host "[core] Running go test..."
        & go test -tags $Tags -ldflags "-checklinkname=0" ./...
        if ($LASTEXITCODE -ne 0) { throw "go test failed with code $LASTEXITCODE" }
    }

    Write-Host "[core] Building full-protocol PhantomCore.exe ($Arch)..."
    Write-Host "[core] Tags: $Tags"
    & go build -v -trimpath -tags $Tags -ldflags $ldflags -o $OutPath .
    if ($LASTEXITCODE -ne 0) { throw "go build failed with code $LASTEXITCODE" }
}
finally {
    Pop-Location
}

if (-not (Test-Path $OutPath) -or (Get-Item $OutPath).Length -lt 1048576) {
    throw "Built core binary looks invalid or too small: $OutPath"
}
Write-Host "[core] Built OK: $OutPath ($([Math]::Round((Get-Item $OutPath).Length / 1MB, 2)) MB)"

if ($FetchCronet) {
    $cronetDest = Join-Path $OutDir "libcronet.dll"
    $cronetVersionFile = Join-Path $RepoRoot "SOURCE_CODE\core\third_party\sing-box\.github\CRONET_GO_VERSION"
    $cronetCommit = if (Test-Path $cronetVersionFile) { (Get-Content $cronetVersionFile -Raw).Trim() } else { "ec9a39c5ba3b4a8d625ede04deaf3c9020afb916" }
    $urls = @(
        "https://github.com/parhelia512/cronet-go/raw/ad5810f59b3c/lib/windows_$Arch/libcronet.dll",
        "https://github.com/sagernet/cronet-go/raw/$cronetCommit/lib/windows_$Arch/libcronet.dll"
    )
    $downloaded = $false
    foreach ($u in $urls) {
        Write-Host "[core] Downloading libcronet.dll from $u ..."
        try {
            Invoke-WebRequest -Uri $u -OutFile $cronetDest -UseBasicParsing
            if ((Test-Path $cronetDest) -and (Get-Item $cronetDest).Length -gt 102400) {
                $downloaded = $true
                Write-Host "[core] Saved $cronetDest"
                break
            }
        } catch {
            Write-Warning "Download attempt failed ($u): $($_.Exception.Message)"
        }
    }
    if (-not $downloaded) {
        Write-Warning "Could not download libcronet.dll automatically. NaiveProxy outbound requires libcronet.dll beside PhantomCore.exe."
    }
}
