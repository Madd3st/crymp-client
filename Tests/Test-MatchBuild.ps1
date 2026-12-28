# Only fixture bytes. The game must never start on a failed check.
$ErrorActionPreference = 'Stop'
$read = Join-Path $PSScriptRoot '../Tools/Read-MatchBuild.ps1'
$d = (New-Item -ItemType Directory -Force -Path "$PSScriptRoot/../units/pair-test").FullName
$c = Join-Path $d 'CryMP-Client64.exe'
$s = Join-Path $d 'CryMP-Server64.exe'
$m = Join-Path $d 'sha256.txt'
$meta = Join-Path $d 'source.json'
$sha = '1' * 40
function Assert-Rejected([string]$reason, [string]$expected) {
    try { & $read $d $expected | Out-Null }
    catch { if ($_.Exception.Message -like "*$reason*") { return }; throw }
    throw "Accepted invalid pair ($reason)"
}
'client' | Set-Content -LiteralPath $c
'server' | Set-Content -LiteralPath $s
$server = (Get-FileHash $s).Hash + '  CryMP-Server64.exe'
$client = (Get-FileHash $c).Hash + '  CryMP-Client64.exe'
$server | Set-Content -LiteralPath $m
Assert-Rejected 'Missing checksum'
$client,$server,$server | Set-Content -LiteralPath $m
Assert-Rejected 'Duplicate checksum'
$client,$server | Set-Content -LiteralPath $m
@{sha=$sha; run=12; manifest_sha256=(Get-FileHash $m).Hash} | ConvertTo-Json | Set-Content -LiteralPath $meta
if ((& $read $d $sha).ci.sha -ne $sha) { throw 'Incorrect revision' }
# Stop at the launcher's busy-game check, after it has written match.json.
# -Set must not overwrite the pair used for the manifest and the next run.
& {
    function Get-Process { [pscustomobject]@{ ProcessName='CryMP-Test'; Id=42 } }
    New-Item -ItemType Directory -Force -Path "$d/Game/Levels/Multiplayer/PS/Shore" | Out-Null
    $trial = Join-Path $d ([guid]::NewGuid().ToString('N'))
    try {
        & "$PSScriptRoot/../Tools/Run-Match.ps1" -Map PS/Shore -Build $d -ExpectedSha $sha -Game $d -Out $trial -Runs 2 -Set 'wb_ps_vehicles=1','wb_bot_ps_sticky=1'
        throw 'Expected a simulated busy game'
    } catch { if ($_.Exception.Message -notlike '*already running (pid 42)*') { throw } }
    $file = Get-ChildItem -LiteralPath $trial -Recurse -File -Filter match.json
    $saved = Get-Content -Raw -LiteralPath $file.FullName | ConvertFrom-Json
    if ($saved.ci.sha -ne $sha -or $saved.ci.run -ne 12 -or
        $saved.server_sha256 -ne (Get-FileHash $s).Hash -or $saved.client_sha256 -ne (Get-FileHash $c).Hash -or
        $saved.settings.wb_ps_vehicles -ne 1 -or $saved.settings.wb_bot_ps_sticky -ne 1) {
        throw 'Launcher lost the verified pair or settings in match.json'
    }
}
Assert-Rejected 'revision' ('2' * 40)
'wrong' | Set-Content -LiteralPath $s
Assert-Rejected 'Checksum mismatch for CryMP-Server'
'server' | Set-Content -LiteralPath $s
'wrong' | Set-Content -LiteralPath $c
Assert-Rejected 'Checksum mismatch for CryMP-Client'
'client' | Set-Content -LiteralPath $c
$server,$client | Set-Content -LiteralPath $m
Assert-Rejected 'mismatched sha256.txt'
Write-Output 'Match build checks passed'
