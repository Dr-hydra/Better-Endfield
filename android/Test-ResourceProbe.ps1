# Manual log collection. This explicitly restarts the game on the named test device.
param(
    [Parameter(Mandatory=$true)][string]$Serial,
    [string]$Adb = 'adb',
    [switch]$SkipInstall,
    [string]$WorkspaceConfig = '',
    [ValidatePattern('^[a-zA-Z][a-zA-Z0-9_.]+$')][string]$Package = 'com.hypergryph.endfield',
    [ValidateRange(10,60)][int]$Seconds = 30
)
$ErrorActionPreference = 'Stop'
$taskRepo = Split-Path $PSScriptRoot -Parent
$taskOutput = Join-Path $taskRepo ('artifacts/android-refactor/probe-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $taskOutput | Out-Null
. (Join-Path $PSScriptRoot 'tools/TestHostSupport.ps1')
$taskState = & $Adb -s $Serial get-state
if ($LASTEXITCODE -ne 0 -or "$taskState".Trim() -ne 'device') { throw 'ADB target unavailable.' }
$taskGame = & $Adb -s $Serial shell pm path $Package
if ($LASTEXITCODE -ne 0 -or "$taskGame" -notmatch 'package:') { throw 'Game not installed on the named target.' }
$taskUid = & $Adb -s $Serial shell id -u
if ($LASTEXITCODE -ne 0 -or "$taskUid".Trim() -ne '0') {
    throw 'This diagnostic capture needs root ADB. Run adb -s <serial> root first.'
}
$taskPrevious = [string](& $Adb -s $Serial shell getprop debug.betterendfieldnext.resource_probe)
if ($LASTEXITCODE -ne 0 -or $taskPrevious -match '[^a-zA-Z0-9_./,;=:+-]') {
    throw 'Cannot safely read and restore the previous probe setting.'
}
if (-not $SkipInstall) {
    $taskApk = Resolve-BEAndroidDebugApk $WorkspaceConfig
    Write-Output "Installing the debug module on $Serial for $Package diagnostics."
    & $Adb -s $Serial install -r $taskApk
    if ($LASTEXITCODE -ne 0) { throw 'APK installation failed.' }
}
try {
    & $Adb -s $Serial shell am force-stop $Package
    if ($LASTEXITCODE -ne 0) { throw 'Unable to stop the selected game.' }
    & $Adb -s $Serial shell setprop debug.betterendfieldnext.resource_probe 1
    if ($LASTEXITCODE -ne 0) { throw 'Unable to enable the debug probe.' }
    & $Adb -s $Serial shell "monkey -p $Package 1" > (Join-Path $taskOutput 'launch.log') 2>&1
    if ($LASTEXITCODE -ne 0) { throw 'Unable to launch game.' }
    Start-Sleep -Seconds $Seconds
    $taskPid = [string](& $Adb -s $Serial shell pidof $Package)
    if ($LASTEXITCODE -ne 0 -or $taskPid -notmatch '^\d+$') { throw 'No single game process to capture.' }
    $failures = @()
    & $Adb -s $Serial logcat -d "--pid=$taskPid" -t 4000 > (Join-Path $taskOutput 'logcat.log')
    if ($LASTEXITCODE -ne 0) { $failures += 'logcat' }
    & $Adb -s $Serial shell "cat /data/user/0/$Package/cache/betterendfieldnext-diagnostics.log" > (Join-Path $taskOutput 'runtime.log') 2>&1
    if ($LASTEXITCODE -ne 0) { $failures += 'runtime' }
    & $Adb -s $Serial shell 'grep BetterEndfieldNext /data/adb/lspd/log/modules*' > (Join-Path $taskOutput 'framework.log') 2>&1
    if ($LASTEXITCODE -ne 0) { $failures += 'framework' }
    if ($failures.Count) { throw "Incomplete diagnostic capture ($($failures -join ', ')). See $taskOutput" }
} finally {
    & $Adb -s $Serial shell am force-stop $Package
    $stopFailed = $LASTEXITCODE -ne 0
    & $Adb -s $Serial shell "setprop debug.betterendfieldnext.resource_probe '$taskPrevious'"
    if ($LASTEXITCODE -ne 0) { throw 'Unable to restore debug probe setting.' }
    $restored = [string](& $Adb -s $Serial shell getprop debug.betterendfieldnext.resource_probe)
    if ($LASTEXITCODE -ne 0 -or $restored -cne $taskPrevious) { throw 'Debug probe setting does not match its original value.' }
    if ($stopFailed) { throw 'Game stop failed. Check the selected test device.' }
}
Write-Output "Probe evidence: $taskOutput"
Write-Output 'Inspect current process timestamps: logs may also contain earlier runs. Log capture alone is not a passing test.'
