param(
    [ValidateSet('win-x64', 'win-arm64')][string]$Runtime = 'win-x64',
    [string]$Dotnet = 'dotnet'
)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path $PSScriptRoot -Parent
$destination = Join-Path $repoRoot "artifacts/$Runtime"
& $Dotnet publish "$PSScriptRoot/RokuRemote/RokuRemote.csproj" -c Release -r $Runtime --self-contained true -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -o $destination
if ($LASTEXITCODE -ne 0) { throw 'Windows build failed.' }
Copy-Item -LiteralPath "$repoRoot/LICENSE" -Destination $destination
Copy-Item -LiteralPath "$PSScriptRoot/README.md" -Destination $destination
Write-Host "Ready: $destination/RokuRemote.exe"
