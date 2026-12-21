param(
    [string]$OutDir,
    [string]$QingUiKitRoot = $env:QING_UIKIT_ROOT,
    [string]$InstallRoot
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (!$OutDir) { $OutDir = Join-Path $root 'build/publish/BetterEndfield-WPF' }
$wpfProperties = @()
if ($QingUiKitRoot) { $wpfProperties += "-p:QingUiKitRoot=$QingUiKitRoot" }

dotnet publish (Join-Path $root 'ui/BetterEndfieldNext.Wpf/BetterEndfieldNext.Wpf.vbproj') -c Release -o $OutDir @wpfProperties
if ($LASTEXITCODE -ne 0) { throw 'WPF publish failed.' }
dotnet publish (Join-Path $root 'ui/BetterEndfieldNext.Host/BetterEndfieldNext.Host.csproj') -c Release -o $OutDir
if ($LASTEXITCODE -ne 0) { throw 'RPC Host publish failed.' }
if ($InstallRoot) {
    $resolved = (Resolve-Path -LiteralPath $InstallRoot).Path
    Set-Content -LiteralPath (Join-Path $OutDir 'preview-install-root.txt') -Value $resolved -Encoding utf8
}
