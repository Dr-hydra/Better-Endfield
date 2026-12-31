param(
    [string]$JavaCompiler = 'javac',
    [string]$Java = 'java',
    [string[]]$Cases = @()
)
$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
$productionAudio = Join-Path $repoRoot 'android/app/src/main/java/dev/betterendfield/next/MmdAudio.java'
$testSources = @(Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'stubs'), (Join-Path $PSScriptRoot 'src') -Filter '*.java' -Recurse | ForEach-Object { $_.FullName })
. (Join-Path $repoRoot 'android/tools/TestHostSupport.ps1')
$audioTestOutput = New-BEAndroidTestOutput 'mmd-audio'
try {
    & $JavaCompiler -encoding UTF-8 --release 17 -d $audioTestOutput $productionAudio @testSources
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    if ($Cases.Count -eq 0) {
        $Cases = @(& $Java -cp $audioTestOutput dev.betterendfield.next.MmdAudioJvmTest --list)
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }
    if ($Cases.Count -eq 0) { throw "No Android audio cases discovered" }
    $failed = @()
    foreach ($case in $Cases) {
        & $Java -cp $audioTestOutput dev.betterendfield.next.MmdAudioJvmTest $case
        if ($LASTEXITCODE -ne 0) { $failed += $case }
    }
    Write-Output ('Audio JVM cases: ' + ($Cases.Count - $failed.Count) + '/' + $Cases.Count + ' passed')
    if ($failed.Count -gt 0) {
        Write-Output ('Failing cases: ' + ($failed -join ', '))
        exit 1
    }
} finally {
    Remove-BEAndroidTestOutput $audioTestOutput
}
