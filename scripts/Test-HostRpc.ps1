param(
    [string]$PipeName = "BetterEndfieldNext.Core.SmokeTest"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$hostProj = "$root\ui\BetterEndfieldNext.Host\BetterEndfieldNext.Host.csproj"

Write-Host "==> Starting BetterEndfieldNext.Host on pipe $PipeName..." -ForegroundColor Cyan
dotnet build $hostProj --nologo -v:q
if ($LASTEXITCODE) { throw "Host build failed." }
$proc = Start-Process dotnet -ArgumentList "run --no-build --project `"$hostProj`" -- --pipe $PipeName --parent-pid $PID" -PassThru -WindowStyle Hidden

try {
    $client = New-Object System.IO.Pipes.NamedPipeClientStream(".", $PipeName, [System.IO.Pipes.PipeDirection]::InOut)
    $client.Connect(15000)

    function Read-PipeBytes([byte[]]$buffer) {
        $offset = 0
        while ($offset -lt $buffer.Length) {
            $count = $client.Read($buffer, $offset, $buffer.Length - $offset)
            if (!$count) { throw "Host closed the pipe." }
            $offset += $count
        }
    }

    function Invoke-Rpc([string]$json) {
        $bytes = [System.Text.Encoding]::UTF8.GetBytes($json)
        $len = [System.BitConverter]::GetBytes([int]$bytes.Length)
        $client.Write($len, 0, 4)
        $client.Write($bytes, 0, $bytes.Length)
        $client.Flush()

        $rlen = New-Object byte[] 4
        Read-PipeBytes $rlen
        $size = [System.BitConverter]::ToInt32($rlen, 0)
        $rbuf = New-Object byte[] $size
        Read-PipeBytes $rbuf
        return [System.Text.Encoding]::UTF8.GetString($rbuf)
    }

    function Show-Short([string]$s) {
        $max = [Math]::Min(180, $s.Length)
        if ($s.Length -gt $max) { return $s.Substring(0, $max) + "... ($($s.Length) chars)" }
        return $s
    }

    Write-Host "1. system.ping =>" (Invoke-Rpc '{"jsonrpc":"2.0","id":1,"method":"system.ping"}')
    Write-Host "2. app.bootstrap =>" (Show-Short (Invoke-Rpc '{"jsonrpc":"2.0","id":2,"method":"app.bootstrap"}'))

    $id = 10
    foreach ($mod in @("camera", "display", "settings", "ui", "voice", "music", "actions", "model", "media-screen", "weapon-appearance", "gacha", "combat", "workshop", "custom-model", "about")) {
        $resp = Invoke-Rpc ("{`"jsonrpc`":`"2.0`",`"id`":$id,`"method`":`"schema.getPage`",`"params`":{`"moduleId`":`"$mod`"}}")
        if ($resp -match '"error"\s*:') {
            throw "schema.getPage($mod) failed: $resp"
        }
        Write-Host "   schema.getPage($mod) => OK ($( $resp.Length ) chars)" -ForegroundColor Green
        $id++
    }

    $shutResp = Invoke-Rpc '{"jsonrpc":"2.0","id":99,"method":"system.shutdown"}'
    Write-Host "3. system.shutdown =>" $shutResp
    if ($shutResp -notmatch '"ok"\s*:\s*true') { throw "system.shutdown failed: $shutResp" }
    Write-Host "==> All RPC smoke tests passed!" -ForegroundColor Green
}
finally {
    if ($client) { $client.Dispose() }
    if (-not $proc.WaitForExit(2000)) { $proc.Kill() }
}
