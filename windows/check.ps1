param([string]$Dotnet)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/sdk.ps1"
$sdk = Resolve-RokuDotnet $Dotnet
Push-Location (Split-Path $PSScriptRoot -Parent)
try {
    & $sdk run --project "$PSScriptRoot/RokuRemote.Tests" -c Release
    if ($LASTEXITCODE -ne 0) { throw 'Roku protocol tests failed.' }
    & $sdk run --project "$PSScriptRoot/RokuRemote.UiTests" -c Release
    if ($LASTEXITCODE -ne 0) { throw 'Windows UI smoke tests failed.' }
} finally { Pop-Location }
