[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ToolDirectory,
    [Parameter(Mandatory)][string]$WorkDirectory
)
$ErrorActionPreference = 'Stop'
$toolRoot = (Resolve-Path -LiteralPath $ToolDirectory).Path
$terminal = Join-Path $toolRoot 'BetterEndfieldNext.BemTools.exe'
$cli = Join-Path $toolRoot 'BetterEndfieldNext.BemConverter.exe'
foreach ($file in @($terminal, $cli, (Join-Path $toolRoot 'docs/BEM_CREATOR_GUIDE.md'))) {
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing toolchain file: $file" }
}
$work = Join-Path ([IO.Path]::GetFullPath($WorkDirectory)) ('CLI 中文测试 ' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $toolRoot 'examples/multi-resource/project') -Destination (Join-Path $work 'project') -Recurse
$output = Join-Path $work 'project/dist/synthetic.bem'
if (Test-Path -LiteralPath $output) { throw 'The portable example must not contain a previously built package.' }

# The caller's working directory must govern relative paths, even for the
# double-click entry point. Exercise the packaged converter and launcher together.
Push-Location -LiteralPath $work
try {
    $version = (& $terminal --version) -join [Environment]::NewLine
    $terminalVersion = [Diagnostics.FileVersionInfo]::GetVersionInfo($terminal).ProductVersion
    if ($LASTEXITCODE -ne 0 -or !$version.Contains('BEM Tools ' + $terminalVersion)) {
        throw "Terminal/converter version mismatch: $terminalVersion / $version"
    }
    $help = (& $terminal --help) -join " "
    if ($LASTEXITCODE -ne 0 -or $help -notmatch 'new-project' -or $help -notmatch 'preview package.bem') { throw 'Missing converter or preview help.' }
    if (Get-Command node -ErrorAction SilentlyContinue) {
        $previewHelp = (& $terminal preview --help) -join " "
        if ($LASTEXITCODE -ne 0 -or $previewHelp -notmatch 'preview package.bem') { throw 'Missing preview host.' }
    }
    $build = & $terminal 'project/export.bemproj.json'
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $output)) { throw "Project build failed: $build" }
    $inspection = & $terminal $output --json
    if ($LASTEXITCODE -ne 0 -or !(($inspection -join [Environment]::NewLine | ConvertFrom-Json).ok)) {
        throw "Terminal inspection failed: $inspection"
    }
    $validationText = & $cli validate $output --resource weapon --platform android-arm64
    if ($LASTEXITCODE -ne 0) { throw 'Export failed resource/platform validation.' }
    $validation = ($validationText -join [Environment]::NewLine) | ConvertFrom-Json
    if (!$validation.success -or $validation.format_version -ne '1.4') { throw 'Unexpected validation report.' }
    Write-Output "Portable terminal smoke passed: $version, Unicode paths, build, inspect, Android weapon validation."
}
finally {
    Pop-Location
}
