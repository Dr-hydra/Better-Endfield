param(
    [string]$MainClasses,
    [string]$AndroidJar,
    [string]$ServiceJar,
    [string]$JsonJar,
    [string]$VoiceCatalogSample,
    [string]$InstalledCatalogSample,
    [string]$WorkspaceConfig = ''
)
$ErrorActionPreference = 'Stop'
$overlayAndroid = Split-Path -Parent $PSScriptRoot
. (Join-Path (Split-Path -Parent $overlayAndroid) 'scripts/Workspace.ps1')
$overlayWorkspace = Get-BEWorkspace -Config $WorkspaceConfig
Set-BEWorkspaceEnvironment $overlayWorkspace
$overlayTests = Join-Path $overlayAndroid 'app/src/test/java/dev/betterendfield/next'
$overlayHostTests = Join-Path $overlayAndroid 'app/src/testHost/java/dev/betterendfield/next'
. (Join-Path $PSScriptRoot 'TestHostSupport.ps1')
if (-not $MainClasses) {
    $MainClasses = Join-Path $overlayWorkspace.paths.build 'next/android/gradle/app/intermediates/javac/debug/compileDebugJavaWithJavac/classes'
}
if (-not (Test-Path -LiteralPath $MainClasses -PathType Container)) {
    throw 'Build :app:compileDebugJavaWithJavac first or pass -MainClasses.'
}
if (-not $AndroidJar) {
    $AndroidJar = Join-Path $overlayWorkspace.tools.android_sdk 'platforms/android-37/android.jar'
}
if (-not $JsonJar) {
    $JsonJar = & $overlayWorkspace.tools.python -B (Join-Path $PSScriptRoot 'host_classpath.py') --json
    if ($LASTEXITCODE -ne 0) { throw 'Pass -JsonJar for the Android host tests.' }
}
if (-not $ServiceJar) {
    $ServiceJar = & $overlayWorkspace.tools.python -B (Join-Path $PSScriptRoot 'host_classpath.py') --service
    if ($LASTEXITCODE -ne 0) { throw 'Pass -ServiceJar for the Android host tests.' }
}
foreach ($jar in @($AndroidJar, $JsonJar, $ServiceJar)) {
    if (-not (Test-Path -LiteralPath $jar -PathType Leaf)) { throw "Missing host dependency $jar" }
}
$overlayOutput = New-BEAndroidTestOutput 'overlay-host'
try {
    $overlayClasspath = @($overlayOutput, $JsonJar, $MainClasses, $ServiceJar, $AndroidJar) -join [IO.Path]::PathSeparator
    $isolated = @('GameResourceStoreHostTest', 'MmdInstalledResourcesTest', 'VoicePackagesHostTest',
        'ModuleSettingsFovTest', 'BemOverlayPreparationTest')
    $hostTests = $isolated + @('OverlayModelCatalogStateTest', 'OverlayReconnectPolicyTest')
    $logic = @('OverlayWritePolicyTest', 'BemHotSwitchUpdateTest', 'BemPreviewFilesTest', 'OverlayGeometryTest',
        'FrameworkServiceWaitTest', 'ThemeShuffleTest', 'UiLanguagePolicyTest', 'VoiceCatalogRouteDecoderTest')
    $overlaySources = @(
        (Join-Path $overlayAndroid 'app/src/testHost/java/android/content/Context.java'),
        (Join-Path $overlayHostTests 'AppLanguage.java')
    )
    foreach ($test in $hostTests) { $overlaySources += Join-Path $overlayHostTests "$test.java" }
    foreach ($test in $logic) { $overlaySources += Join-Path $overlayTests "$test.java" }
    & javac -encoding UTF-8 --release 17 -proc:none -cp $overlayClasspath -d $overlayOutput @overlaySources
    if ($LASTEXITCODE -ne 0) { throw 'Android host test compilation failed' }
    foreach ($test in ($hostTests + $logic)) {
        $arguments = @()
        if ($isolated -contains $test) { $arguments += $overlayOutput }
        if ($test -eq 'VoiceCatalogRouteDecoderTest' -and $VoiceCatalogSample) { $arguments += $VoiceCatalogSample }
        if ($test -eq 'OverlayModelCatalogStateTest' -and $InstalledCatalogSample) { $arguments += $InstalledCatalogSample }
        & java -ea -cp $overlayClasspath "dev.betterendfield.next.$test" @arguments
        if ($LASTEXITCODE -ne 0) { throw "Android host regression failed: $test" }
    }
} finally {
    Remove-BEAndroidTestOutput $overlayOutput
}
