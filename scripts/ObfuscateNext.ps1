[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$AssemblyPath,
    [Parameter(Mandatory)][string]$CorePath,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [Parameter(Mandatory)][string]$ToolPath
)
$ErrorActionPreference = 'Stop'
$assembly = Get-Item -LiteralPath $AssemblyPath
$core = Get-Item -LiteralPath $CorePath
$output = [IO.Path]::GetFullPath($OutputDirectory)
[void][IO.Directory]::CreateDirectory($output)
$escape = { param($value) [Security.SecurityElement]::Escape($value) }

# Each executable and its copy of Core form one rename set. Host calls internal
# Core APIs via InternalsVisibleTo. Both sides must use exactly the same map.
$rules = if ($assembly.Name -eq 'BetterEndfieldNext.dll') {
    '    <SkipType name="BetterEndfieldNext.Wpf.*" skipMethods="false" />'
}
$configuration = @"
<Obfuscator>
  <Var name="InPath" value="$(& $escape $assembly.DirectoryName)" />
  <Var name="OutPath" value="$(& $escape $output)" />
  <Var name="KeepPublicApi" value="true" />
  <Var name="HidePrivateApi" value="true" />
  <Var name="RenameProperties" value="false" />
  <Var name="RenameEvents" value="false" />
  <Var name="RenameFields" value="false" />
  <Var name="HideStrings" value="false" />
  <Var name="SkipGenerated" value="true" />
  <Var name="AnalyzeXaml" value="true" />
  <AssemblySearchPath path="$(& $escape $core.DirectoryName)" />
  <Module file="$(& $escape $core.FullName)">
    <SkipNamespace name="BetterEndfieldNext.Core.Models" />
    <SkipNamespace name="BetterEndfieldNext.Core.Serialization" />
    <SkipNamespace name="BetterEndfieldNext.Core.Rpc" />
    <SkipNamespace name="BetterEndfieldNext.Core.Schema" />
    <SkipType name="*AnonymousType*" />
    <SkipMethod type="*" name=".ctor" />
  </Module>
  <Module file="$(& $escape $assembly.FullName)">
$rules
    <SkipType name="*AnonymousType*" />
    <SkipMethod type="*" name=".ctor" />
  </Module>
</Obfuscator>
"@
$config = Join-Path $output 'obfuscar.xml'
[IO.File]::WriteAllText($config, $configuration, [Text.UTF8Encoding]::new($false))
& $ToolPath $config
if ($LASTEXITCODE -ne 0) { throw "Obfuscar failed for $($assembly.Name) with exit code $LASTEXITCODE." }
foreach ($file in $assembly, $core) {
    $result = Get-Item -LiteralPath (Join-Path $output $file.Name)
    if ($result.Length -eq 0) { throw "Empty output: $result" }
}
Write-Host "Obfuscation map: $output\Mapping.txt"
