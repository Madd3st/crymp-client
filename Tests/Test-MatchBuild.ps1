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
