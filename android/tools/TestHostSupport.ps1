function New-BEAndroidTestOutput {
    param([string]$Label)
    $directory = Join-Path ([IO.Path]::GetTempPath()) ("be-" + $Label + "-" + [guid]::NewGuid().ToString('N'))
    return (New-Item -ItemType Directory -Path $directory -ErrorAction Stop).FullName
}

function Remove-BEAndroidTestOutput {
    param([string]$Directory)
    $resolved = (Resolve-Path -LiteralPath $Directory -ErrorAction Stop).Path
    $temp = (Resolve-Path -LiteralPath ([IO.Path]::GetTempPath()) -ErrorAction Stop).Path.TrimEnd([IO.Path]::DirectorySeparatorChar)
    if ((Split-Path -Parent $resolved) -ne $temp -or (Split-Path -Leaf $resolved) -notmatch '^be-[a-z0-9-]+-[a-f0-9]{32}$') {
        throw "Unexpected test directory: $resolved"
    }
    Remove-Item -LiteralPath $resolved -Force -Recurse
}

function Get-BEAndroidTextSources {
    $app = Join-Path $PSScriptRoot '../app/src'
    Join-Path $app 'main/java/dev/betterendfield/next/Text.java'
    Join-Path $app 'main/java/dev/betterendfield/next/UiLanguagePolicy.java'
    Join-Path $app 'testHost/java/dev/betterendfield/next/AppLanguage.java'
}

function Resolve-BEAndroidDebugApk {
    param([string]$WorkspaceConfig)
    . (Join-Path $PSScriptRoot '../../scripts/Workspace.ps1')
    $workspace = Get-BEWorkspace -Config $WorkspaceConfig
    $apk = Join-Path $workspace.paths.build 'next/android/gradle/app/outputs/apk/debug/app-debug.apk'
    if (-not (Test-Path -LiteralPath $apk -PathType Leaf)) {
        throw "Build :app:assembleDebug first. Missing $apk"
    }
    return (Resolve-Path -LiteralPath $apk).Path
}
