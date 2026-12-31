param(
    [string]$PipeName,
    [string]$WorkspaceConfig,
    [string]$InstallRoot
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Workspace.ps1')
$workspace = Get-BEWorkspace -Config $WorkspaceConfig
Set-BEDesktopBuildTools $workspace
$project = Join-Path $workspace.repo_root 'ui/BetterEndfieldNext.Host/BetterEndfieldNext.Host.csproj'
$buildRoot = Join-Path $workspace.paths.build 'tests/host-rpc'
$buildOptions = @($project, '-p:Configuration=Debug', '-p:Platform=x64', "-p:BEWorkspaceBuildRoot=$buildRoot", '--nologo')
& $workspace.tools.dotnet build @buildOptions
if ($LASTEXITCODE) { throw 'Host build failed.' }
$target = & $workspace.tools.dotnet msbuild @buildOptions -getProperty:TargetPath
if ($LASTEXITCODE) { throw 'Unable to resolve Host target.' }
$hostExe = [IO.Path]::ChangeExtension($target.Trim(), '.exe')
$rpcArguments = @('-B', (Join-Path $workspace.repo_root 'ui/tests/Test-SharedHostRpc.py'), $hostExe)
if ($InstallRoot) { $rpcArguments += $InstallRoot }
$originalPipe = $env:BE_TEST_PIPE_NAME
try {
    $env:BE_TEST_PIPE_NAME = $PipeName
    & $workspace.tools.python @rpcArguments
    if ($LASTEXITCODE) { throw "Shared Host RPC tests failed ($LASTEXITCODE)." }
} finally {
    $env:BE_TEST_PIPE_NAME = $originalPipe
}
