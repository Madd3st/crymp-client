# Actual launcher, real short-lived fixture processes. Never use an installed game or a CI binary.
$ErrorActionPreference = 'Stop'
$launcher = (Resolve-Path "$PSScriptRoot/../Tools/Run-Match.ps1").Path
$fixture = (New-Item -ItemType Directory -Path "$PSScriptRoot/../units/q-$([IO.Path]::GetRandomFileName())").FullName
$server = "$fixture/CryMP-Server64.exe"
& cl.exe /nologo /std:c++17 /EHsc /D_CRT_SECURE_NO_WARNINGS "$PSScriptRoot/MatchServerStub.cpp" "/Fo:$fixture/stub.obj" "/Fe:$server"
if ($LASTEXITCODE) { throw 'Fixture compile failed' }
'client' | Set-Content "$fixture/CryMP-Client64.exe"
foreach ($kind in 'Client','Server') {
    $file = "CryMP-$($kind)64.exe"
    ((Get-FileHash "$fixture/$file").Hash + "  $file") | Add-Content "$fixture/sha256.txt" -Encoding ascii
}
$revision = 'a' * 40
@{sha=$revision;run=123;attempt=1;manifest_sha256=(Get-FileHash "$fixture/sha256.txt").Hash} |
    ConvertTo-Json | Set-Content "$fixture/source.json"
function gh {
    if ($args[1] -ne 'repos/Madd3st/crymp-client/actions/runs/123') { throw 'Unexpected CI query' }
    @{name='WarsBots CI'; conclusion='success'; head_sha=$revision; run_attempt=1; event='push'} | ConvertTo-Json
}
foreach ($map in 'IA/Steelmill','IA/Quarry','PS/Shore') {
    $folder = New-Item -ItemType Directory -Path "$fixture/Game/Levels/Multiplayer/$map"
    'fixture' | Set-Content "$folder/level.pak"
}
$port = Get-Random -Minimum 30000 -Maximum 44000
$common = @{Build=$fixture; Game=$fixture; ExpectedSha=$revision; Port=$port}
function Read-FixtureRuns([string]$path, [int]$count) {
    $files = @(Get-ChildItem "$fixture/$path" -Recurse -Filter execution.json | Sort-Object FullName)
    if ($files.Count -ne $count) { throw "Expected $count receipts in $path" }
    $ports = @()
    foreach ($file in $files) {
        $receipt = Get-Content -Raw $file.FullName | ConvertFrom-Json
        $start = (Get-Content "$($file.DirectoryName)/LocalAppData/started.txt").Split(' ')
        if ($receipt.pid -ne [int]$start[0] -or $receipt.port -ne [int]$start[1] -or $receipt.port -in $ports) {
            throw 'Unexpected port, PID or shared data directory'
        }
        if (Get-Process -Id $receipt.pid -ErrorAction SilentlyContinue) { throw "Left process $($receipt.pid)" }
        $ports += $receipt.port
        $receipt | Add-Member -NotePropertyName started -NotePropertyValue ([long]$start[2]) -PassThru
    }
}

'crash' | Set-Content "$fixture/scenario.txt" -Encoding ascii
try {
    & $launcher @common -Out "$fixture/crash" -Map IA/Steelmill -Seconds 60 -Runs 3 -Parallel 2
    throw 'Crash accepted'
} catch { if ($_.Exception.Message -notlike '*server exited with 17*') { throw } }
$r = @(Read-FixtureRuns crash 3)
if ($r[0].problem -or $r[1].problem -notlike '*exited with 17*' -or $r[2].problem -or
    $r[1].started - $r[0].started -ge 1100 -or $r[2].started - $r[0].started -lt 1100) { throw 'Queue or crash isolation failed' }

'suite' | Set-Content "$fixture/scenario.txt" -Encoding ascii
& $launcher @common -Suite -Out "$fixture/suite" -Parallel 2
$s = @(Read-FixtureRuns suite 3)
if (!$s[1].native -or [Math]::Abs($s[1].started - $s[2].started) -ge 1100) { throw 'Shore and Steelmill did not overlap' }
$page = Get-ChildItem "$fixture/suite/Suite-*/Match.md"
if ((Get-Content $page.FullName -Raw) -notmatch '1x') { throw 'Suite speed missing' }

'fast' | Set-Content "$fixture/scenario.txt" -Encoding ascii
try {
    & $launcher @common -Out "$fixture/fast" -Map IA/Steelmill -Seconds 60 -Runs 4 -Speed 8
    throw 'Bad acceleration accepted'
} catch { if ($_.Exception.Message -notlike '*Speed outside 10%*') { throw } }
$f = @(Read-FixtureRuns fast 4)
if ($f[0].problem -or $f[0].measured_speed -lt 7.2 -or $f[1].problem -notlike '*Speed outside*' -or
    $f[2].problem -notlike '*confirmation*' -or $f[3].problem -notlike '*reset*') { throw 'Speed checks failed' }
$manifest = Get-Content -Raw "$fixture/fast/*/match.json"
$cfg = $manifest | ConvertFrom-Json
if ($cfg.speed -ne 8 -or $cfg.parallel -ne 6 -or $manifest -match 'password' -or
    (Get-Content -Raw "$fixture/fast/*/Match.md") -notmatch '8x') { throw 'Speed metadata failed' }

# Stop the PowerShell pipeline as on Ctrl+C. A separate instance of the same stub must survive.
'cancel' | Set-Content "$fixture/scenario.txt" -Encoding ascii
$ps = [PowerShell]::Create()
$foreign = $null
try {
    [void]$ps.AddCommand($launcher).AddParameters($common).AddParameters(@{
        Out="$fixture/cancel";Map='IA/Steelmill';Seconds=60;Runs=2
    })
    $async = $ps.BeginInvoke()
    $deadline = [Diagnostics.Stopwatch]::StartNew()
    do {
        Start-Sleep -Milliseconds 100
        $marks = @(Get-ChildItem "$fixture/cancel" -Recurse -Filter started.txt -ErrorAction SilentlyContinue)
    } until ($marks.Count -eq 2 -or $async.IsCompleted -or $deadline.Elapsed.TotalSeconds -gt 15)
    if ($marks.Count -ne 2) { throw "Missing cancellation fixtures $($ps.Streams.Error)" }
    $foreign = Start-Process -FilePath $server -WindowStyle Hidden -PassThru
    $ps.Stop()
    if ($foreign.HasExited) { throw 'Stopped foreign process' }
    foreach ($mark in $marks) {
        $owned = [int](Get-Content $mark.FullName).Split(' ')[0]
        if (Get-Process -Id $owned -ErrorAction SilentlyContinue) { throw "Cancellation leaked $owned" }
    }
} finally {
    $ps.Dispose()
    if ($foreign -and !$foreign.HasExited) { $foreign.Kill(); $foreign.WaitForExit() }
}
Write-Output 'Match queue PASS: ports, overlap, crash, suite, speed, cancellation, ownership'
