param(
    [string]$JavaCompiler = 'javac',
    [string]$Java = 'java',
    [string]$JsonJar = $env:BE_ANDROID_JSON_JAR
)
$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
. (Join-Path $repoRoot 'android/tools/TestHostSupport.ps1')
if (-not $JsonJar) {
    $JsonJar = & python -B (Join-Path $repoRoot 'android/tools/host_classpath.py') --json
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
if (-not (Test-Path -LiteralPath $JsonJar -PathType Leaf)) { throw 'Pass -JsonJar or BE_ANDROID_JSON_JAR for org.json' }
$mediaOutput = New-BEAndroidTestOutput 'media-screen'
try {
    $mediaSources = @(Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'stubs'), (Join-Path $PSScriptRoot 'src') -Filter '*.java' -Recurse | ForEach-Object FullName)
    $mediaProduction = Join-Path $repoRoot 'android/app/src/main/java/dev/betterendfield/next/MediaScreenFiles.java'
    & $JavaCompiler -encoding UTF-8 --release 17 -cp $JsonJar -d $mediaOutput $mediaProduction @mediaSources
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & $Java -cp ($mediaOutput + [IO.Path]::PathSeparator + $JsonJar) dev.betterendfield.next.MediaScreenFilesTest (Join-Path $mediaOutput 'fixtures')
    exit $LASTEXITCODE
} finally {
    Remove-BEAndroidTestOutput $mediaOutput
}
