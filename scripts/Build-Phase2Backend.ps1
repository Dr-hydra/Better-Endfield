param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Debug"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

Write-Host "==> Building BetterEndfieldNext.Core ($Configuration)..." -ForegroundColor Cyan
dotnet build "$root\ui\BetterEndfieldNext.Core\BetterEndfieldNext.Core.csproj" -c $Configuration

Write-Host "==> Building BetterEndfieldNext.Host ($Configuration)..." -ForegroundColor Cyan
if ($Configuration -eq "Release") {
    dotnet publish "$root\ui\BetterEndfieldNext.Host\BetterEndfieldNext.Host.csproj" -c Release -r win-x64
    dotnet publish "$root\ui\BetterEndfieldNext.BemTools.Cli\BetterEndfieldNext.BemTools.Cli.csproj" -c Release -r win-x64
} else {
    dotnet build "$root\ui\BetterEndfieldNext.Host\BetterEndfieldNext.Host.csproj" -c Debug
    dotnet build "$root\ui\BetterEndfieldNext.BemTools.Cli\BetterEndfieldNext.BemTools.Cli.csproj" -c Debug
}
Write-Host "==> Phase 2 backend build completed." -ForegroundColor Green
