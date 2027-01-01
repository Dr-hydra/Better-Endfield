[CmdletBinding()]
param(
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",

    [string]$PublishDir = "",

    [string]$WorkspaceConfig = "",

    [ValidateRange(0, 64)]
    [int]$Parallel = 0,

    # Set by scripts/ci/windows.ps1. There the generated inputs come from an
    # already-verified core archive, so the cross-artifact freshness checks
    # carry no signal -- and the two files they read (the 12 MB voice manifest
    # and the combat build report) are deliberately absent from the archive.
    [switch]$SkipStaleInputChecks,

    # Signing belongs to the release host. An ephemeral build agent has no
    # certificate, and copying one onto it defeats the point of keeping the
    # key off the build machines.
    [switch]$SkipSigning,

    # Keep a plain single-file build available for local diagnostics.
    [switch]$SkipObfuscation,

    # The DSH bundle is released as its own asset by the tools job, which is
    # also the only job that builds the Python CLI tree it needs.
    [switch]$SkipDshPlugin
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot 'Workspace.ps1')
$ws = Get-BEWorkspace -Config $WorkspaceConfig
Set-BEWorkspaceEnvironment $ws
Set-BEDesktopBuildTools $ws
$repoRoot = $ws.repo_root
$cmake = $ws.tools.cmake
$dotnet = $ws.tools.dotnet
$python = $ws.tools.python
$nativeRoot = Join-Path $repoRoot "native"
$platformBuild = Join-Path $ws.paths.build "next\windows\win-x64\$Configuration"
$nativeBuild = Join-Path $platformBuild "native"
$uiProject = Join-Path $repoRoot "ui\BetterEndfieldNext.Wpf\BetterEndfieldNext.Wpf.vbproj"
$hostProject = Join-Path $repoRoot "ui\BetterEndfieldNext.Host\BetterEndfieldNext.Host.csproj"
$manifestRoot = $ws.resource_update.outputs.manifests
$voiceManifest = Join-Path $manifestRoot "voice\voice-event-media-manifest.json"
$voiceCatalogIndex = $ws.resource_update.outputs.voice_index
$combatSemantics = Join-Path $manifestRoot "combat\combat-semantics.besem"
$buffSourceMap = Join-Path $manifestRoot "combat\buff-sources.bemap"
$combatSemanticsReport = Join-Path $manifestRoot "combat\combat-semantics-report.json"
$publishDir = if ([string]::IsNullOrWhiteSpace($PublishDir)) {
    Join-Path $platformBuild "publish"
}
else {
    [System.IO.Path]::GetFullPath($PublishDir)
}

foreach ($command in @($cmake, $dotnet, $python)) {
    if (-not (Get-Command $command -ErrorAction SilentlyContinue)) {
        throw "Configured build command was not found: $command"
    }
}

if (-not $SkipStaleInputChecks) {
    if (-not (Test-Path -LiteralPath $voiceManifest -PathType Leaf) -or
        -not (Test-Path -LiteralPath $voiceCatalogIndex -PathType Leaf)) {
        throw "Voice manifest or embedded catalog index is missing. Run scripts\UpdateResourceManifests.ps1."
    }
    $catalogIndexMetadata = Get-Content -LiteralPath $voiceCatalogIndex -Raw |
        ConvertFrom-Json
    $voiceManifestSha256 = (Get-FileHash -LiteralPath $voiceManifest -Algorithm SHA256).Hash
    if ($catalogIndexMetadata.kind -ne 'betterendfield-voice-catalog-index' -or
        $catalogIndexMetadata.sourceManifestSha256 -ne $voiceManifestSha256) {
        throw "The embedded voice catalog index is stale. Run scripts\UpdateResourceManifests.ps1."
    }
    if (-not (Test-Path -LiteralPath $combatSemantics -PathType Leaf) -or
        -not (Test-Path -LiteralPath $combatSemanticsReport -PathType Leaf)) {
        throw "Combat semantics catalogue or build report is missing. Run scripts\BuildCombatSemantics.py."
    }
    if (-not (Test-Path -LiteralPath $buffSourceMap -PathType Leaf) -or
        (Get-Content -LiteralPath $buffSourceMap -TotalCount 1) -notin @("BESOURCE`t1", "BESOURCE`t2")) {
        throw "Buff source map is missing or invalid. Run tools\CombatDataExporter\export_combat_data.py."
    }
    $combatReportMetadata = Get-Content -LiteralPath $combatSemanticsReport -Raw |
        ConvertFrom-Json
    $combatSemanticsSha256 = (Get-FileHash -LiteralPath $combatSemantics `
        -Algorithm SHA256).Hash
    if ($combatReportMetadata.kind -ne 'betterendfield-combat-semantics-build-report' -or
        $combatReportMetadata.schemaVersion -ne 1 -or
        $combatReportMetadata.catalogueSha256 -ne $combatSemanticsSha256) {
        throw "The bundled combat semantics catalogue is stale or invalid. Run scripts\BuildCombatSemantics.py."
    }
}

# Build beside the destination. A failed compile cannot destroy the last layout.
$publishTarget = [IO.Path]::GetFullPath($publishDir)
$publishParent = Split-Path -Parent $publishTarget.TrimEnd('\','/')
$checkTarget = @((Join-Path $PSScriptRoot 'workspace_config.py'), 'check-publish', $publishTarget)
if ($WorkspaceConfig) { $checkTarget += @('--config', $WorkspaceConfig) }
& $python @checkTarget
if ($LASTEXITCODE -ne 0) { throw "Unsafe publish directory: $publishTarget" }
$transaction = [Guid]::NewGuid().ToString('N')
$publishDir = Join-Path $publishParent ".be-stage-$transaction"
$previousDir = Join-Path $publishParent ".be-previous-$transaction"
New-Item -ItemType Directory -Path $publishDir -ErrorAction Stop | Out-Null

$obfuscar = Join-Path $ws.paths.toolchains 'obfuscar\obfuscar.console.exe'
$obfuscate = $Configuration -eq 'Release' -and !$SkipObfuscation
if ($obfuscate -and !(Test-Path -LiteralPath $obfuscar -PathType Leaf)) {
    Write-Warning "Obfuscar not found at $obfuscar. Publishing without obfuscation."
    $obfuscate = $false
}
# The WPF app and RPC Host share the installed .NET 10 Desktop Runtime.
# Keep each app's assemblies and native libraries in its own executable.
foreach ($project in @($uiProject, $hostProject)) {
    & $dotnet publish $project -c $Configuration -r win-x64 -o $publishDir `
        --self-contained false -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true `
        -p:PublishDocumentationFiles=false -p:DebugType=None -p:DebugSymbols=false `
        "-p:BEObfuscate=$obfuscate" "-p:BEObfuscarPath=$obfuscar" "-p:BEWorkspaceBuildRoot=$($ws.paths.build)"
    if ($LASTEXITCODE -ne 0) {
        throw "Publish failed for $project with exit code $LASTEXITCODE."
    }
}

# Publishing WPF restores the shared WebView2 SDK even on a clean runner.
# Ask NuGet for the resolved package so custom package caches work as well.
$webViewPackage = & $dotnet msbuild $uiProject -nologo -verbosity:quiet -getProperty:PkgMicrosoft_Web_WebView2 `
    "-p:Configuration=$Configuration" -p:RuntimeIdentifier=win-x64 "-p:BEWorkspaceBuildRoot=$($ws.paths.build)" |
    Select-Object -Last 1
if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace($webViewPackage)) {
    throw "Could not resolve the WPF WebView2 SDK for the model overlay."
}
$webViewSdk = Join-Path $webViewPackage.Trim() 'build\native'

$configureArgs = @('-S', $nativeRoot, '-B', $nativeBuild, '-G', 'Visual Studio 17 2022', '-A', 'x64')
$configureArgs += "-DBE_WEBVIEW2_SDK:PATH=$webViewSdk"
$configureArgs += "-DBE_REQUIRE_MODEL_WEBVIEW:BOOL=$($Configuration -eq 'Release')"
if ($env:BE_CMAKE_LAUNCHER) {
    # CI sets this to sccache. Embedded debug info (/Z7) is required so cached
    # objects do not fight over a shared PDB under a parallel MSVC build.
    $configureArgs += "-DCMAKE_C_COMPILER_LAUNCHER=$env:BE_CMAKE_LAUNCHER"
    $configureArgs += "-DCMAKE_CXX_COMPILER_LAUNCHER=$env:BE_CMAKE_LAUNCHER"
    $configureArgs += '-DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded'
}
& $cmake @configureArgs
if ($LASTEXITCODE -ne 0) {
    throw "Better Endfield native configuration failed with exit code $LASTEXITCODE."
}

$nativeBuildArgs = @('--build', $nativeBuild, '--config', $Configuration, '--target', 'BetterEndfieldNext.Layout', '--parallel')
if ($Parallel -gt 0) { $nativeBuildArgs += $Parallel }
& $cmake @nativeBuildArgs
if ($LASTEXITCODE -ne 0) {
    throw "Better Endfield native build failed with exit code $LASTEXITCODE."
}

& (Join-Path $PSScriptRoot "BuildBemTools.ps1") -WorkspaceConfig $WorkspaceConfig `
    -SkipSigning:$SkipSigning -SkipDshPlugin:$SkipDshPlugin
$bemTools = Join-Path $ws.paths.build "tools\bem\dist\BetterEndfieldNext.BemConverter"
New-Item -ItemType Directory -Force -Path (Join-Path $publishDir "tools") | Out-Null
# The standalone creator ZIP keeps its composer. Exclude it and its commands
# from the installed manager, even when both share the same converter build.
$managerTools = Join-Path $publishDir "tools\BemConverter"
New-Item -ItemType Directory -Force -Path $managerTools | Out-Null
Get-ChildItem -LiteralPath $bemTools -Force |
    Where-Object { $_.Name -ne 'BemCompose' } |
    Copy-Item -Destination $managerTools -Recurse -Force
foreach ($creatorFile in @('docs\BEM_COMPOSER_PC.md',
    'skills\bem-creator\references\BEM_COMPOSER_PC.md',
    'skills\bem-creator\references\BEM_COMPOSITION.md',
    'skills\bem-creator\scripts\bem_compose.py')) {
    $file = Join-Path $managerTools $creatorFile
    if (Test-Path -LiteralPath $file -PathType Leaf) { Remove-Item -LiteralPath $file -Force }
}
New-Item -ItemType Directory -Force -Path (Join-Path $publishDir "docs") | Out-Null
$documentNames = @("BEM_CREATOR_GUIDE.md", "BEM_FORMAT_SPEC.md", "BEM_V1_4_SPEC.md", "BEM_RUNTIME_COMPATIBILITY.md", "BEM_SOURCE_MOD_CONVERSION.md", "STEAM_CN_LAUNCH.md")
$resolveDocuments = @'
import json, sys
from pathlib import Path
sys.path.insert(0, str(Path(sys.argv[1]) / 'scripts'))
from workspace_config import load_workspace
ws = load_workspace(repo_root=sys.argv[1])
print(json.dumps([{'source': str(ws.document(name)), 'basename': name} for name in sys.argv[2:]]))
'@
$documentJson = & $python -c $resolveDocuments $repoRoot @documentNames
if ($LASTEXITCODE -ne 0) { throw "Release document paths could not be resolved." }
foreach ($document in (($documentJson -join "`n") | ConvertFrom-Json)) {
    $documentDestination = Join-Path $publishDir "docs\$($document.basename)"
    if ($document.basename -eq 'BEM_V1_4_SPEC.md') {
        $specText = [System.IO.File]::ReadAllText($document.source).Replace(
            '../../tools/CustomModel/profiles/bem14-drafts/README.md',
            '../tools/BemConverter/profiles/bem14-drafts/README.md')
        [System.IO.File]::WriteAllText($documentDestination, $specText, [System.Text.UTF8Encoding]::new($false))
    } else {
        Copy-Item -LiteralPath $document.source -Destination $documentDestination -Force
    }
}

$nativeStage = Join-Path $nativeBuild "stage\$Configuration"
if (-not (Test-Path -LiteralPath $nativeStage)) {
    throw "Native stage directory was not produced: $nativeStage"
}
$forbiddenMedia = Get-ChildItem -LiteralPath $nativeStage -Recurse -File |
    Where-Object { $_.Extension -in @(".becat", ".wem", ".pck", ".bnk") }
if ($forbiddenMedia) {
    $paths = $forbiddenMedia.FullName -join [Environment]::NewLine
    throw ("Native stage contains local game-media payloads:" +
        [Environment]::NewLine + $paths)
}
$payloadFiles = Get-ChildItem -LiteralPath (Join-Path $nativeStage "payloads") -File
$unexpectedPayloads = $payloadFiles |
    Where-Object { $_.Name -ne "xinput1_4.dll" }
if ($unexpectedPayloads -or
    -not ($payloadFiles | Where-Object { $_.Name -eq "xinput1_4.dll" })) {
    $names = ($payloadFiles.Name | Sort-Object) -join ", "
    throw "Native payload layout must contain only xinput1_4.dll; found: $names"
}
Copy-Item -LiteralPath (Join-Path $nativeStage "runtime") -Destination $publishDir -Recurse -Force
Copy-Item -LiteralPath (Join-Path $nativeStage "modules") -Destination $publishDir -Recurse -Force
Copy-Item -LiteralPath (Join-Path $nativeStage "loaders") -Destination $publishDir -Recurse -Force
Copy-Item -LiteralPath (Join-Path $nativeStage "payloads") -Destination $publishDir -Recurse -Force
# Creator tools may have compiled BemCompose in this staging tree.
Copy-Item -LiteralPath (Join-Path $nativeStage "tools\BemPreview") -Destination (Join-Path $publishDir "tools") -Recurse -Force

# Direct game-resource extractor used by the BEM previewer (Windows game or Android ADB).
$nativePreviewProject = Join-Path $repoRoot "tools\CustomModel\NativePreview\NativePreview.csproj"
$nativePreviewOut = Join-Path $publishDir "tools\BemPreview\NativePreview"
& $dotnet publish $nativePreviewProject -c $Configuration -o $nativePreviewOut --no-self-contained `
    "-p:BEWorkspaceBuildRoot=$($ws.paths.build)"
if ($LASTEXITCODE -ne 0) { throw "Native preview extractor build failed with exit code $LASTEXITCODE." }

$resourceArgs = @((Join-Path $PSScriptRoot 'BuildResourcePacks.py'), '--platform', 'windows', '--type', 'core', '--bundled', '--output', (Join-Path $publishDir 'resources'))
foreach ($legacyData in @('model-character-names.json','model-character-names-en.json','actions/pose_aglina.bin','actions/pose_liino.bin','combat-semantics.besem','buff-sources.bemap')) {
    $legacyFile = Join-Path (Join-Path $publishDir 'modules') $legacyData
    if (Test-Path -LiteralPath $legacyFile -PathType Leaf) { Remove-Item -LiteralPath $legacyFile -Force }
}
if ($WorkspaceConfig) { $resourceArgs += @('--workspace-config', $WorkspaceConfig) }
& $python @resourceArgs
if ($LASTEXITCODE -ne 0) { throw 'External core resource staging failed.' }

$forbiddenReleaseMedia = Get-ChildItem -LiteralPath $publishDir -Recurse -File |
    Where-Object { $_.Extension -in @(".becat", ".wem", ".pck", ".bnk") }
if ($forbiddenReleaseMedia) {
    $paths = $forbiddenReleaseMedia.FullName -join [Environment]::NewLine
    throw ("Final release contains local game-media payloads:" +
        [Environment]::NewLine + $paths)
}
$runtimeMarkers = Get-ChildItem -LiteralPath $publishDir -Recurse -File |
    Where-Object {
        $_.Name -in @(
            "BetterEndfieldNext-bootstrap.loaded",
            "BetterEndfieldNext-bootstrap-host.status")
    }
if ($runtimeMarkers) {
    $paths = $runtimeMarkers.FullName -join [Environment]::NewLine
    throw ("Final release contains runtime marker files:" +
        [Environment]::NewLine + $paths)
}
$requiredReleaseFiles = @(
    "BetterEndfieldNext.exe",
    "BetterEndfieldNext.Host.exe",
    "loaders\BetterEndfieldNext.Launcher.exe",
    "tools\BemConverter\BetterEndfieldNext.BemConverter.exe",
    "tools\BemPreview\BetterEndfieldNext.BemPreview.exe",
    "tools\BemPreview\NativePreview\BetterEndfield.NativePreview.exe",
    "tools\BemPreview\NativePreview\BetterEndfield.NativePreview.dll",
    "tools\BemPreview\NativePreview\BetterEndfield.NativePreview.runtimeconfig.json",
    "tools\BemPreview\NativePreview\BetterEndfield.NativePreview.deps.json",
    "tools\BemPreview\NativePreview\AnimeStudio.dll",
    "tools\BemPreview\NativePreview\AnimeStudio-LICENSE.txt",
    "tools\BemPreview\NativePreview\Texture2DDecoderNative.dll",
    "tools\BemPreview\NativePreview\bem_acl.exe",
    "docs\BEM_CREATOR_GUIDE.md",
    "docs\BEM_V1_4_SPEC.md",
    "docs\STEAM_CN_LAUNCH.md",
    "modules\BetterEndfieldNext.CustomModel.dll",
    "modules\betterendfieldnext.custom_model.module.ini",
    "runtime\BetterEndfieldNext.Host.dll",
    "runtime\BetterEndfieldNext.MediaCapture.exe",
    "runtime\BetterEndfieldNext.GameInputBridge.dll",
    "modules\BetterEndfieldNext.Model.dll",
    "modules\BetterEndfieldNext.Voice.dll",
    "modules\BetterEndfieldNext.Music.dll",
    "modules\BetterEndfieldNext.MediaScreen.dll",
    "modules\BetterEndfieldNext.UiModule.dll",
    "modules\BetterEndfieldNext.Camera.dll",
    "modules\BetterEndfieldNext.Actions.dll",
    "modules\BetterEndfieldNext.WeaponAppearance.dll",
    "modules\BetterEndfieldNext.Gacha.dll",
    "modules\BetterEndfieldNext.CombatStats.dll",
    "modules\BetterEndfieldNext.CombatOverlay.exe",
    "modules\BetterEndfieldNext.MmdOverlay.exe",
    "modules\BetterEndfieldNext.ModelOverlay.exe",
    "modules\betterendfieldnext.ui.module.ini",
    "modules\betterendfieldnext.camera.module.ini",
    "modules\betterendfieldnext.actions.module.ini",
    "modules\betterendfieldnext.weapon_appearance.module.ini",
    "modules\betterendfieldnext.gacha.module.ini",
    "modules\betterendfieldnext.music.module.ini",
    "modules\betterendfieldnext.media_screen.module.ini",
    "modules\betterendfieldnext.combat_stats.module.ini",
    "loaders\BetterEndfieldNext.Injector.exe",
    "payloads\xinput1_4.dll"
)
$missingReleaseFiles = $requiredReleaseFiles |
    Where-Object { -not (Test-Path -LiteralPath (Join-Path $publishDir $_) -PathType Leaf) }
if ($missingReleaseFiles) {
    throw "Final release is incomplete: $($missingReleaseFiles -join ', ')"
}

# Persist a complete distributable outside the cleanable publish directory.
$version = ([xml](Get-Content -LiteralPath (Join-Path $repoRoot 'Directory.Build.props') -Raw)).SelectSingleNode('//Version').InnerText.Trim()
if (-not $SkipSigning) {
    & (Join-Path $PSScriptRoot 'SignNextRelease.ps1') -Path $publishDir -WorkspaceConfig $WorkspaceConfig
}
$releaseDir = Get-BEReleaseDirectory -Workspace $ws -Version $version
New-Item -ItemType Directory -Force -Path $releaseDir | Out-Null
$releaseArchive = Join-Path $releaseDir "BetterEndfieldNext-$version-win-x64.zip"
$temporaryArchive = Join-Path $ws.paths.temp ("BetterEndfieldNext-release-" + [Guid]::NewGuid().ToString('N') + '.zip')
Add-Type -AssemblyName System.IO.Compression.FileSystem
try {
    [System.IO.Compression.ZipFile]::CreateFromDirectory($publishDir, $temporaryArchive)
    & $python @checkTarget
    if ($LASTEXITCODE -ne 0) { throw "Publish destination changed during build: $publishTarget" }
    $hadPrevious = Test-Path -LiteralPath $publishTarget -PathType Container
    if ($hadPrevious) { [IO.Directory]::Move($publishTarget, $previousDir) }
    try {
        [IO.Directory]::Move($publishDir, $publishTarget)
        Move-Item -LiteralPath $temporaryArchive -Destination $releaseArchive -Force
    } catch {
        if (-not (Test-Path -LiteralPath $publishDir) -and (Test-Path -LiteralPath $publishTarget)) {
            [IO.Directory]::Move($publishTarget, $publishDir)
        }
        if ($hadPrevious) { [IO.Directory]::Move($previousDir, $publishTarget) }
        throw
    }
    $publishDir = $publishTarget
    if ($hadPrevious) {
        # Preserve unmatched files, including additions to old layouts.
        $previous = Get-Item -LiteralPath $previousDir -Force
        $owned = ($previous.Parent.FullName -eq $publishParent -and $previous.Name -eq ".be-previous-$transaction" -and
            -not ($previous.Attributes -band [IO.FileAttributes]::ReparsePoint))
        if ($owned) {
            foreach ($entry in (Get-ChildItem -LiteralPath $previousDir -Recurse -Force)) {
                $relative = $entry.FullName.Substring($previousDir.Length + 1)
                if (($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
                    -not (Test-Path -LiteralPath (Join-Path $publishDir $relative))) {
                    $owned = $false
                    break
                }
            }
        }
        if ($owned) {
            Remove-Item -LiteralPath $previous.FullName -Recurse -Force -ErrorAction Continue
        } else {
            Write-Warning "Kept the previous layout with additional files at $previousDir"
        }
    }
} finally {
    if (Test-Path -LiteralPath $temporaryArchive) {
        Remove-Item -LiteralPath $temporaryArchive -Force
    }
}

Write-Host ""
Write-Host "Better Endfield build complete: $publishDir"
Write-Host "Release archive: $releaseArchive"
Write-Host "Run BetterEndfieldNext.exe, verify the detected paths, then choose Injector or XInput."
