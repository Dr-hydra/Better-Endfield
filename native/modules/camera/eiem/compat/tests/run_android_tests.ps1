param(
    [string]$HostCxx = "",
    [string]$NdkClang = "",
    [ValidateSet('All', 'Host', 'Ndk')]
    [string]$Mode = 'All'
)
$ErrorActionPreference = 'Stop'
$taskRoot = (Resolve-Path (Join-Path $PSScriptRoot '../../../../../..')).Path
$previousLocation = Get-Location
try {
    Set-Location -LiteralPath $taskRoot
    $includes = @('-Inative/shared/include','-Inative/modules/camera/eiem','-Inative/modules/camera/eiem/upstream','-Inative/modules/camera/eiem/compat')
    $base = 'native/modules/camera/eiem'
    if ($Mode -ne 'Host') {
        $ndkRoots = @('tools/android-toolchain/sdk/ndk')
        if ($env:ANDROID_HOME) { $ndkRoots += Join-Path $env:ANDROID_HOME 'ndk' }
        if ($env:ANDROID_SDK_ROOT) { $ndkRoots += Join-Path $env:ANDROID_SDK_ROOT 'ndk' }
        foreach ($root in $ndkRoots) {
            if ($NdkClang) { break }
            if (Test-Path -LiteralPath $root -PathType Container) {
                $NdkClang = (Get-ChildItem -LiteralPath $root -Filter clang++.exe -Recurse | Select-Object -First 1).FullName
            }
        }
        if ($NdkClang) {
            foreach ($name in @('eiem_slot0.cpp','eiem_slot1.cpp','eiem_slot2.cpp','eiem_slot3.cpp','eiem_body.cpp')) {
                & $NdkClang '--target=aarch64-linux-android24' '-std=c++20' '-fno-char8_t' '-fsyntax-only' '-Wall' '-Wextra' '-Werror' '-Wno-unused-function' @includes "$base/$name"
                if ($LASTEXITCODE) { throw "NDK syntax failed: $name" }
            }
            Write-Output 'PASS: NDK syntax checks (four slots and dispatcher)'
        } elseif ($Mode -eq 'Ndk') { throw 'Android NDK clang++ missing' }
        else { Write-Warning 'SKIP: Android NDK clang++ missing. Running only host fixtures.' }
    }
    if ($Mode -eq 'Ndk') { return }
    if (!$HostCxx) { $HostCxx = (Get-Command g++ -ErrorAction Stop).Source }
    $buildDir = Join-Path $PSScriptRoot '.build'
    New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
    $testFlags = @('-std=c++17','-UNDEBUG','-D__ANDROID__','-DBE_EIEM_ANDROID_OFFLINE_TEST','-static') + $includes
    $single = Join-Path $buildDir 'android_slot_tests.exe'
    & $HostCxx @testFlags "$base/compat/tests/android_slot_tests.cpp" '-o' $single
    if ($LASTEXITCODE) { throw 'Single-slot fixture build failed' }
    & $single
    if ($LASTEXITCODE) { throw 'Single-slot fixture failed' }
    $multi = Join-Path $buildDir 'android_multislot_tests.exe'
    & $HostCxx @testFlags "$base/compat/tests/android_multislot_tests.cpp" "$base/eiem_slot1.cpp" "$base/eiem_slot2.cpp" "$base/eiem_slot3.cpp" "$base/eiem_body.cpp" '-o' $multi
    if ($LASTEXITCODE) { throw 'Four-slot fixture build failed' }
    & $multi
    if ($LASTEXITCODE) { throw 'Four-slot fixture failed' }
} finally {
    Set-Location -LiteralPath $previousLocation.Path
}
