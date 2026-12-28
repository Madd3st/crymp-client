<#
Headless bot matches on this PC, any map, then the order report. One script instead of a copy per QA archive.

  ./Tools/Run-Match.ps1 -Build E:/WarsBots/Builds/<sha> -Map PS/Shore -Runs 3 -Name sticky -Set wb_bot_ps_sticky=1
  ./Tools/Run-Match.ps1 -Build E:/WarsBots/Builds/<sha> -Map IA/Steelmill -Runs 1

-Build: extracted CI pair with sha256.txt. Use -ExpectedSha <40 hex> to require its exact source.json.
Results: <Out>/<map>-<name>-<date>/run-NN.
Every run gets its own LOCALAPPDATA with the navmesh of this checkout and no learned memory, so runs are independent and
the live Memory/Navmesh are never touched. It refuses to start next to a running game and stops only its own process.
#>
[CmdletBinding()]
param(
	[Parameter(Mandatory)][string]$Build,
	[Parameter(Mandatory)][ValidatePattern('^(PS|IA)/\w+$')][string]$Map,
	[ValidateRange(1, 10)][int]$Runs = 1,
	[ValidateRange(60, 7200)][int]$Seconds = 645,
	[ValidatePattern('^[\w-]+$')][string]$Name = 'base',
	[string[]]$Set = @(),
	[string[]]$Bots = @('6 normal', '6 veteran', '3 elite'),
	[string]$Game = 'E:/Steam/steamapps/common/Crysis',
	[string]$Out = 'E:/WarsBots/Matches',
	[int]$Port = 46180,
	[string]$ExpectedSha
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$mode, $level = $Map.Split('/')
$pair = & "$PSScriptRoot/Read-MatchBuild.ps1" $Build $ExpectedSha
if (!$pair.ci) { Write-Warning 'Legacy pair. File checksums match but the build revision is unknown.' }
$exe = (Resolve-Path -LiteralPath (Join-Path $Build 'CryMP-Server64.exe')).Path
if (!(Test-Path -LiteralPath "$Game/Game/Levels/Multiplayer/$Map")) { throw "Map $Map is not installed" }
$mesh = @(Get-ChildItem -LiteralPath "$repo/Tools/RecastBake/meshes" -File -Filter "$level.*")
if (!$mesh.Count) { Write-Warning "No navmesh for ${level}: bots use the fallback graph." }

$settings = [ordered]@{ sv_bind = '127.0.0.1'; sv_lanonly = 1; sv_port = $Port; wb_maxbots = 15; wb_probe_local_test = 1 }
foreach ($line in Get-Content -LiteralPath "$PSScriptRoot/Matches/$($mode.ToLower()).cfg") {
	if ($line -match '^(\w+)\s+(\S+)$') { $settings[$Matches[1]] = $Matches[2] }
}
foreach ($setting in $Set) {
	if ($setting -notmatch '^(wb_\w+)=(-?[\d.]+)$') { throw "-Set expects wb_name=number, got '$setting'" }
	$settings[$Matches[1]] = $Matches[2]
}
foreach ($b in $Bots) { if ($b -notmatch '^\d+ (beginner|normal|veteran|elite)$') { throw "Bad -Bots entry '$b'" } }
$launch = @(); foreach ($k in $settings.Keys) { $launch += "+$k $($settings[$k])" }
$launch += "+map multiplayer/$($Map.ToLower())"
foreach ($b in $Bots) { $launch += "+wb_add $b" }
$launch += '+wb_status'

$root = Join-Path $Out ("$level-$Name-" + (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Path $root -Force | Out-Null
$checkout = git -C $repo rev-parse HEAD
if ($LASTEXITCODE) { throw 'Cannot identify the QA checkout' }
$changes = @(git -C $repo status --porcelain)
if ($LASTEXITCODE) { throw 'Cannot identify local changes' }
[ordered]@{ schema = 2; map = $Map; name = $Name; build = $exe; server_sha256 = $pair.server_sha256
	client_sha256 = $pair.client_sha256; ci = $pair.ci; checkout = $checkout; dirty = ($changes.Count -gt 0)
	mesh = @($mesh | ForEach-Object { @{file=$_.Name; sha256=(Get-FileHash -LiteralPath $_.FullName).Hash} })
	initial_memory = 'empty'; settings = $settings; bots = $Bots; seconds = $Seconds
	launcher_sha256 = (Get-FileHash -LiteralPath $PSCommandPath).Hash } |
	ConvertTo-Json -Depth 5 | Set-Content -LiteralPath "$root/match.json" -Encoding utf8

function Get-TraceTime([string]$path) {
	# the server keeps the file open: read the tail with sharing
	if (!(Test-Path -LiteralPath $path)) { return 0 }
	$f = [IO.File]::Open($path, 'Open', 'Read', 'ReadWrite')
	try {
		$n = [int][Math]::Min(8192, $f.Length); [void]$f.Seek(-$n, 'End')
		$buf = New-Object byte[] $n; $n = $f.Read($buf, 0, $n)
		$m = [regex]::Matches([Text.Encoding]::UTF8.GetString($buf, 0, $n), '(?m)^(\d+\.\d+) ')
		if ($m.Count) { return [double]::Parse($m[$m.Count - 1].Groups[1].Value, [Globalization.CultureInfo]::InvariantCulture) }
		return 0
	} finally { $f.Dispose() }
}

$failed = 0
for ($i = 1; $i -le $Runs; $i++) {
	if ($i -gt 1) {
		$current = & "$PSScriptRoot/Read-MatchBuild.ps1" $Build $ExpectedSha
		if ($current.server_sha256 -ne $pair.server_sha256 -or $current.client_sha256 -ne $pair.client_sha256) {
			throw 'Game binaries changed between runs'
		}
	}
	$busy = @(Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -match '^(CryMP|Crysis)' })
	if ($busy.Count) { throw "Game or server already running (pid $($busy.Id -join ', ')); nothing stopped" }
	if (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue) { throw "UDP $Port is in use" }
	$run = Join-Path $root ('run-{0:00}' -f $i)
	$data = "$run/LocalAppData"
	New-Item -ItemType Directory -Path "$data/WarsBots/Navmesh", "$run/Logs" -Force | Out-Null
	$mesh | Copy-Item -Destination "$data/WarsBots/Navmesh"
	$log = "$run/Logs/server.log"; $trace = "$data/WarsBots/Logs/server.bots.log"

	$si = New-Object Diagnostics.ProcessStartInfo $exe
	$si.WorkingDirectory = $Game; $si.UseShellExecute = $false; $si.CreateNoWindow = $true
	$si.Arguments = "-dir `"$Game`" -headless -logfile `"$log`" " + ($launch -join ' ')
	$si.EnvironmentVariables['LOCALAPPDATA'] = (Resolve-Path -LiteralPath $data).Path
	Write-Host "run $i/$Runs $Map $Name ..."
	$p = [Diagnostics.Process]::Start($si)
	$problem = $null; $seen = 0.0; $moved = Get-Date
	try {
		while ($true) {
			Start-Sleep -Seconds 3
			$t = Get-TraceTime $trace
			if ($t -ge $Seconds) { break }
			if ($p.HasExited) { $problem = "server exited with $($p.ExitCode) at $t s"; break }
			if ($t -gt $seen) { $seen = $t; $moved = Get-Date }
			elseif ($t -lt $seen - 60) { $problem = "level restarted after $seen s"; break }
			elseif (((Get-Date) - $moved).TotalSeconds -gt 150) { $problem = "no progress for 150 s at $t s"; break }
		}
	} finally { if (!$p.HasExited) { $p.Kill(); [void]$p.WaitForExit(10000) } }
	if (Test-Path -LiteralPath $trace) {
		Copy-Item -LiteralPath $trace -Destination "$run/Logs/server.bots.log"
		$status = Select-String -LiteralPath $trace -Pattern 'gate=\d+ levelReady=\d+ bots=\d+/\d+' | Select-Object -First 1
		if ($status) { Write-Host $status.Line } else { Write-Warning 'No explicit server status in bot trace' }
		$added = (Select-String -LiteralPath $trace -Pattern ' created EntityId=').Count
		if (!$added) { $problem = 'no bots were created' }
	} elseif (!$problem) { $problem = 'no bot trace' }
	if ($problem) { $failed++; Write-Warning "run ${i}: $problem"; break }
}
if ($mode -eq 'PS') {
    & python -B "$repo/Tools/OfflineCheck/ride_report.py" @(Get-ChildItem -LiteralPath $root -Directory -Filter 'run-*' | ForEach-Object FullName) --output "$root/rides.json"
    if ($LASTEXITCODE) { throw 'Vehicle report failed' }
	& python -B "$repo/Tools/OfflineCheck/order_report.py" @(Get-ChildItem -LiteralPath $root -Directory | ForEach-Object FullName) --json "$root/orders.json"
}
& python -B "$repo/Tools/wb_ai_metrics.py" @(Get-ChildItem -LiteralPath $root -Recurse -Filter server.bots.log | Where-Object { $_.Directory.Parent.Name -like 'run-*' } | ForEach-Object FullName) --output "$root/bots.json"
Write-Host "Results: $root"
if ($failed) { throw "$failed of $Runs runs are incomplete" }
if ($settings['wb_qa_motion'] -in '1','2','3','4','5','6') {
    & python -B "$repo/Tools/OfflineCheck/motion_range.py" --mode $settings['wb_qa_motion'] @(Get-ChildItem -LiteralPath $root -Directory -Filter 'run-*' | ForEach-Object FullName)
    if ($LASTEXITCODE) { throw 'Missing physical recovery or shore crossing in the motion range' }
}
