[CmdletBinding()]
param([string]$SdkRoot, [string]$InstallerSo)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../../../..')).Path
if (-not $SdkRoot) {
    $SdkRoot = @((Join-Path $repo 'tools/android-toolchain/sdk'), $env:ANDROID_HOME, $env:ANDROID_SDK_ROOT) |
        Where-Object { $_ -and (Test-Path -LiteralPath (Join-Path $_ 'build-tools')) } | Select-Object -First 1
}
if (-not $SdkRoot) { throw 'Pass -SdkRoot with a local Android SDK.' }
$tools = Get-ChildItem -LiteralPath (Join-Path $SdkRoot 'build-tools') -Directory |
    Where-Object { $_.Name -match '^\d+\.\d+\.\d+$' } | Sort-Object { [version]$_.Name } -Descending |
    Select-Object -First 1 -ExpandProperty FullName
$platform = Get-ChildItem -LiteralPath (Join-Path $SdkRoot 'platforms') -Directory |
    Where-Object { $_.Name -match '^android-\d+$' } | Sort-Object { [int]$_.Name.Substring(8) } -Descending |
    Select-Object -First 1 -ExpandProperty FullName
$android = Join-Path $platform 'android.jar'
$build = Join-Path $repo 'build/native-preview-lab'
$out = $build
$appJava = Join-Path $repo 'android/app/src/main/java/dev/betterendfield/next'
$libraryName = 'libbetterendfieldnext_installer.so'
if (-not $InstallerSo) {
    $candidate = Join-Path $repo "build/next/android/gradle/app/intermediates/cxx/*/*/obj/arm64-v8a/$libraryName"
    $InstallerSo = Get-ChildItem -Path $candidate -File -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1 -ExpandProperty FullName
}
if (-not $InstallerSo) { throw 'Pass -InstallerSo pointing to the current arm64-v8a installer library.' }
$library = Get-Item -LiteralPath $InstallerSo -ErrorAction Stop
$header = [byte[]]::new(20)
$stream = $library.OpenRead()
try {
    if ($stream.Read($header, 0, 20) -ne 20 -or [BitConverter]::ToUInt32($header, 0) -ne 0x464c457f -or
        $header[4] -ne 2 -or $header[5] -ne 1 -or [BitConverter]::ToUInt16($header, 18) -ne 183) {
        throw 'The installer library must be an ARM64 ELF binary.'
    }
} finally { $stream.Dispose() }
Write-Host "Lab installer: $($library.FullName) ($($library.LastWriteTime))"
$stage = Join-Path $build ([Guid]::NewGuid().ToString('N'))
$assets = Join-Path $stage 'assets/bem-preview'
$classes = Join-Path $stage 'classes'
$key = Join-Path $build 'lab-debug.keystore'
$apk = Join-Path $out 'NativePreviewLab.apk'
$javaBin = Split-Path -Parent (Get-Command javac.exe -CommandType Application | Select-Object -First 1).Source

function Invoke-LabTool([string]$Exe, [string[]]$ToolArgs) {
    & $Exe @ToolArgs
    if ($LASTEXITCODE -ne 0) { throw "$Exe failed (exit $LASTEXITCODE)." }
}

try {
    foreach ($path in $assets, $classes, $out) { [void][IO.Directory]::CreateDirectory($path) }
    foreach ($file in Get-ChildItem -LiteralPath (Join-Path $repo 'resources/bem-preview') -File) {
        if ($file.Name -eq 'index.html' -or $file.Extension -in '.css','.js') {
            Copy-Item -LiteralPath $file.FullName -Destination $assets
        }
    }
    $unsigned = Join-Path $stage 'unsigned.apk'
    $aligned = Join-Path $stage 'aligned.apk'
    $signed = Join-Path $stage 'signed.apk'
    Invoke-LabTool (Join-Path $tools 'aapt2.exe') @('link','-o',$unsigned,'-I',$android,
        '--manifest',(Join-Path $PSScriptRoot 'AndroidManifest.xml'))
    Invoke-LabTool (Join-Path $javaBin 'javac.exe') @('-encoding','UTF-8','--release','17',
        '-classpath',$android,'-d',$classes,(Join-Path $PSScriptRoot 'MainActivity.java'),(Join-Path $PSScriptRoot 'Smoke.java'),
        (Join-Path $PSScriptRoot 'BemPreviewActivity.java'),(Join-Path $appJava 'BemPreviewFiles.java'))
    $bytecode = @(Get-ChildItem -LiteralPath $classes -File -Recurse -Filter '*.class' | Select-Object -ExpandProperty FullName)
    Invoke-LabTool (Join-Path $javaBin 'java.exe') (@('-cp',(Join-Path $tools 'lib/d8.jar'),'com.android.tools.r8.D8',
        '--debug','--min-api','29','--lib',$android,'--output',$stage) + $bytecode)
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::Open($unsigned, [IO.Compression.ZipArchiveMode]::Update)
    try {
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, (Join-Path $stage 'classes.dex'), 'classes.dex')
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $library.FullName, "lib/arm64-v8a/$libraryName")
        # Windows aapt2 can emit a backslash in a nested asset key.
        # Android AssetManager only resolves slash-delimited APK entries.
        foreach ($file in Get-ChildItem -LiteralPath $assets -File) {
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $file.FullName, ('assets/bem-preview/' + $file.Name))
        }
    } finally { $zip.Dispose() }
    Invoke-LabTool (Join-Path $tools 'zipalign.exe') @('4',$unsigned,$aligned)

    # This dedicated development key stays in ignored build output. It never uses the product key.
    if (-not (Test-Path -LiteralPath $key)) {
        Invoke-LabTool (Join-Path $javaBin 'keytool.exe') @('-genkeypair','-keystore',$key,'-storepass','android',
            '-alias','lab','-keypass','android','-keyalg','RSA','-keysize','2048','-validity','3650','-dname','CN=Native Preview Lab')
    }
    $signer = Join-Path $tools 'lib/apksigner.jar'
    Invoke-LabTool (Join-Path $javaBin 'java.exe') @('-jar',$signer,'sign','--ks',$key,'--ks-key-alias','lab',
        '--ks-pass','pass:android','--v4-signing-enabled','false','--out',$signed,$aligned)
    Invoke-LabTool (Join-Path $javaBin 'java.exe') @('-jar',$signer,'verify',$signed)
    $verify = [IO.Compression.ZipFile]::OpenRead($signed)
    try {
        $native = $verify.GetEntry("lib/arm64-v8a/$libraryName")
        if (!$native -or $native.Length -ne $library.Length) { throw 'Missing or incomplete installer library.' }
        foreach ($file in Get-ChildItem -LiteralPath $assets -File) {
            $entry = $verify.GetEntry('assets/bem-preview/' + $file.Name)
            if (!$entry -or $entry.Length -ne $file.Length) { throw "Missing APK asset $($file.Name)" }
        }
    } finally { $verify.Dispose() }
    Copy-Item -LiteralPath $signed -Destination $apk -Force
    Write-Output $apk
} finally {
    if (Test-Path -LiteralPath $stage) {
        $target = (Resolve-Path -LiteralPath $stage).Path
        if ((Split-Path -Parent $target) -ne (Resolve-Path -LiteralPath $build).Path -or
            (Split-Path -Leaf $target) -notmatch '^[0-9a-f]{32}$') { throw 'Unexpected build path.' }
        Remove-Item -LiteralPath $target -Recurse -Force
    }
}
