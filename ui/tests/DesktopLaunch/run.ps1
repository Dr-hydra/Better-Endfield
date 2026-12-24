[CmdletBinding()]
param([string]$WorkspaceConfig = '', [string]$PreviousProxyPath = '')
$ErrorActionPreference = 'Stop'
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
. (Join-Path $repoRoot 'scripts/Workspace.ps1')
$ws = Get-BEWorkspace -Config $WorkspaceConfig
Set-BEDesktopBuildTools $ws
$testRoot = Join-Path $ws.paths.build 'desktop-launch-tests'
$project = Join-Path $PSScriptRoot 'DesktopLaunch.csproj'
& $ws.tools.dotnet build $project -c Release "-p:BEWorkspaceBuildRoot=$testRoot" --nologo
if ($LASTEXITCODE -ne 0) { throw 'Desktop launch test build failed.' }
$bin = Join-Path $testRoot 'dotnet/DesktopLaunch/AnyCPU/bin/Release/net9.0'
$fixtureArgs = @($testRoot)
if ($PreviousProxyPath) { $fixtureArgs += [IO.Path]::GetFullPath($PreviousProxyPath) }
& $ws.tools.dotnet (Join-Path $bin 'DesktopLaunch.dll') @fixtureArgs
if ($LASTEXITCODE -ne 0) { throw 'Desktop launch regression failed.' }
