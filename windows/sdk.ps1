# Resolve an SDK compatible with global.json, not just a dotnet runtime.
function Resolve-RokuDotnet {
    param([string]$Requested)
    $repoRoot = Split-Path $PSScriptRoot -Parent
    $candidates = if ($Requested) { @($Requested) } else { @('dotnet', (Join-Path $repoRoot '.tools/dotnet/dotnet.exe')) }
    Push-Location $repoRoot
    try {
        foreach ($candidate in $candidates) {
            $command = Get-Command $candidate -ErrorAction SilentlyContinue
            if (-not $command) { continue }
            # Windows PowerShell 5 treats native stderr as an error even when redirected.
            $previousPreference = $ErrorActionPreference
            try {
                $ErrorActionPreference = 'Continue'
                $sdkVersion = & $command.Source --version 2>$null
            } finally { $ErrorActionPreference = $previousPreference }
            if ($LASTEXITCODE -eq 0 -and "$sdkVersion" -match '^10\.0\.\d+$') {
                return $command.Source
            }
        }
    } finally { Pop-Location }
    throw 'A stable .NET 10 SDK is required (a runtime alone is insufficient). Install it with: winget install --id Microsoft.DotNet.SDK.10 --exact. Then reopen PowerShell, or pass -Dotnet C:/path/to/dotnet.exe. A compatible SDK in .tools/dotnet is also detected automatically.'
}
