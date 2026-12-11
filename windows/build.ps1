param(
    [ValidateSet('win-x64', 'win-arm64')][string]$Runtime = 'win-x64',
    [string]$Dotnet,
    [string]$OutputDirectory
)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot -Parent
$destination = if ($OutputDirectory) { [System.IO.Path]::GetFullPath($OutputDirectory) } else { Join-Path $repoRoot "artifacts/$Runtime" }
$targetExe = Join-Path $destination 'RokuRemote.exe'
if (Get-Process RokuRemote -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $targetExe }) {
    throw "RokuRemote.exe is running from $destination. Close it before rebuilding, or pass -OutputDirectory to publish elsewhere."
}
. "$PSScriptRoot/sdk.ps1"
$sdk = Resolve-RokuDotnet $Dotnet
& "$PSScriptRoot/check.ps1" -Dotnet $sdk
Push-Location $repoRoot
try {
    & $sdk publish "$PSScriptRoot/RokuRemote/RokuRemote.csproj" -c Release -r $Runtime --self-contained true -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -o $destination
    if ($LASTEXITCODE -ne 0) { throw 'Windows build failed.' }
} finally { Pop-Location }
Copy-Item -LiteralPath "$repoRoot/LICENSE" -Destination $destination
Copy-Item -LiteralPath "$PSScriptRoot/README.md" -Destination $destination
Write-Host "Ready: $destination/RokuRemote.exe"
