param([ValidateSet('Original', 'Test')][string] $Mode = 'Original')
$ErrorActionPreference = 'Stop'
$install = Split-Path -Parent $PSScriptRoot
$modules = Join-Path $install 'modules'
$manifest = Join-Path $modules 'betterendfieldnext.custom_model.module.ini'
$normal = Join-Path $PSScriptRoot 'original.ini'
$test = Join-Path $PSScriptRoot 'test.ini'
if (Get-Process -Name 'Endfield' -ErrorAction SilentlyContinue) {
    throw 'Exit Endfield before switching the model runtime.'
}
function Read-PrefabLabManifestBytes([string] $Path) {
    return [Convert]::ToBase64String([IO.File]::ReadAllBytes($Path))
}
$current = Read-PrefabLabManifestBytes $manifest
if ($current -cne (Read-PrefabLabManifestBytes $normal) -and $current -cne (Read-PrefabLabManifestBytes $test)) {
    throw 'The installed module manifest has been updated independently. No changes made.'
}
if ($Mode -eq 'Test') {
    $source = $test
    foreach ($item in @((Join-Path $modules 'BetterEndfieldNext.PrefabLab.dll'), (Join-Path $PSScriptRoot 'index.json'))) {
        if (!(Test-Path -LiteralPath $item -PathType Leaf)) { throw "Missing test file: $item" }
    }
} else {
    $source = $normal
    if (!(Test-Path -LiteralPath (Join-Path $modules 'BetterEndfieldNext.CustomModel.dll') -PathType Leaf)) {
        throw 'Original model module is missing.'
    }
}
if ($current -cne (Read-PrefabLabManifestBytes $source)) {
    $temporary = Join-Path $modules ([IO.Path]::GetRandomFileName() + '.tmp')
    [IO.File]::Copy($source, $temporary, $false)
    [IO.File]::Replace($temporary, $manifest, (Join-Path $PSScriptRoot 'previous.ini'))
}
if ((Read-PrefabLabManifestBytes $manifest) -cne (Read-PrefabLabManifestBytes $source)) {
    throw 'Module selection did not persist.'
}
Write-Output "Model runtime selected for next launch: $Mode"
