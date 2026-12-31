param([string]$DependencyDirectory = '')
$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
. (Join-Path $repoRoot 'android/tools/TestHostSupport.ps1')
$mmdOutput = New-BEAndroidTestOutput 'mmd-import'
try {
    $arguments = @('--archive', '--xz')
    if ($DependencyDirectory) { $arguments += @('--directory', $DependencyDirectory) }
    $mmdClasspath = & python -B (Join-Path $repoRoot 'android/tools/host_classpath.py') @arguments
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $mmdSources = @('MmdVmdParser.java', 'MmdImportArchive.java', 'MmdImportPlan.java') | ForEach-Object {
        Join-Path $repoRoot ('android/app/src/main/java/dev/betterendfield/next/' + $_)
    }
    $mmdSources += @(Get-BEAndroidTextSources)
    $mmdTest = Join-Path $PSScriptRoot 'src/dev/betterendfield/next/MmdImportJvmTest.java'
    & javac -encoding UTF-8 --release 17 -cp $mmdClasspath -d $mmdOutput @mmdSources $mmdTest
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & java -cp ($mmdOutput + [IO.Path]::PathSeparator + $mmdClasspath) dev.betterendfield.next.MmdImportJvmTest
    exit $LASTEXITCODE
} finally {
    Remove-BEAndroidTestOutput $mmdOutput
}
