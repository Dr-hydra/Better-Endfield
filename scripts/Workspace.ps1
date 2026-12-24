function Get-BEWorkspace {
    param([string]$Config = '')
    $workspaceScript = Join-Path $PSScriptRoot 'workspace_config.py'
    $env:PYTHONDONTWRITEBYTECODE = '1'
    $workspaceBootstrap = Get-Command python -ErrorAction SilentlyContinue
    if (-not $workspaceBootstrap) { throw 'Python is required to resolve workspace configuration.' }
    $workspaceArgs = @($workspaceScript, 'resolve')
    if ($Config) { $workspaceArgs += @('--config', $Config) }
    $workspaceText = & $workspaceBootstrap.Source @workspaceArgs
    if ($LASTEXITCODE -ne 0) { throw 'Workspace configuration could not be resolved.' }
    return (($workspaceText -join "`n") | ConvertFrom-Json)
}

function Get-BEReleaseDirectory {
    param($Workspace, [string]$Version = '')
    if (-not $Version) {
        $props = [xml](Get-Content -LiteralPath (Join-Path $Workspace.repo_root 'Directory.Build.props') -Raw)
        $Version = $props.SelectSingleNode('//Version').InnerText.Trim()
    }
    if ($Version -notmatch '^\d+\.\d+\.\d+(?:[-+][A-Za-z0-9.-]+)?$') {
        throw "Invalid release version: $Version"
    }
    return Join-Path $Workspace.paths.releases $Version
}

function Set-BEWorkspaceEnvironment {
    param($Workspace)
    New-Item -ItemType Directory -Path $Workspace.paths.temp -Force | Out-Null
    $env:TEMP = $Workspace.paths.temp
    $env:TMP = $Workspace.paths.temp
    $env:TMPDIR = $Workspace.paths.temp
    $env:PYTHONDONTWRITEBYTECODE = '1'
    $env:BE_WORKSPACE_ROOT = $Workspace.repo_root
    $env:BE_WORKSPACE_BUILD_ROOT = $Workspace.paths.build
    $env:BE_WORKSPACE_TEMP_ROOT = $Workspace.paths.temp
    $env:BE_WORKSPACE_ANDROID_SDK = $Workspace.tools.android_sdk
    $env:BE_WORKSPACE_DOBBY_ROOT = $Workspace.tools.android_dobby
    if ($Workspace.config_file) { $env:BE_WORKSPACE_CONFIG = $Workspace.config_file }
}

# Both desktop publishing and the standalone terminal build follow global.json.
# A local override may still name an old SDK or a removed Visual Studio install.
function Set-BEDesktopBuildTools {
    param($Workspace)
    $tools = $Workspace.tools
    if (-not (Get-Command $tools.cmake -ErrorAction SilentlyContinue)) {
        $tools.cmake = (Get-Command cmake -CommandType Application | Select-Object -First 1).Source
    }
    $sdk = ([IO.File]::ReadAllText((Join-Path $Workspace.repo_root 'global.json')) | ConvertFrom-Json).sdk.version
    $dotnet = $tools.dotnet
    if (-not (Get-Command $dotnet -ErrorAction SilentlyContinue) -or
        -not (& $dotnet --list-sdks | Where-Object { $_.StartsWith(([version]$sdk).ToString(2) + '.') })) {
        $tools.dotnet = (Get-Command dotnet -CommandType Application | Select-Object -First 1).Source
    }
}
