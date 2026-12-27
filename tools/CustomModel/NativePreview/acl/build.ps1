[CmdletBinding()]
param(
    [string]$OutputDirectory = (Join-Path $PSScriptRoot '../../../../output/native-preview-prototype/bin')
)

$ErrorActionPreference = 'Stop'
$destination = [System.IO.Path]::GetFullPath($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory))
$build = Join-Path $destination 'acl-build'
$cmake = (Get-Command cmake.exe -CommandType Application -ErrorAction Stop).Source

& $cmake -S $PSScriptRoot -B $build
if ($LASTEXITCODE -ne 0) { throw 'Could not configure bem_acl.' }
& $cmake --build $build --config Release --target bem_acl
if ($LASTEXITCODE -ne 0) { throw 'Could not compile bem_acl.' }
& $cmake --install $build --config Release --prefix $destination
if ($LASTEXITCODE -ne 0) { throw 'Could not install bem_acl.' }
