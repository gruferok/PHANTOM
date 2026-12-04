param(
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$ForwardArgs
)
$ErrorActionPreference = "Stop"
& (Join-Path $PSScriptRoot "..\build_core.ps1") @ForwardArgs
