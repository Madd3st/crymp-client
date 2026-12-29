<#
Headless bot matches on this PC, any map, then the order report. One script instead of a copy per QA archive.

  ./Tools/Run-Match.ps1 -Build E:/WarsBots/Builds/<sha> -Map PS/Shore -Runs 3 -Name rides -Set wb_ps_vehicles=1
  ./Tools/Run-Match.ps1 -Build E:/WarsBots/Builds/<sha> -Map IA/Steelmill -Runs 1

-Build: extracted CI pair with sha256.txt. Use -ExpectedSha <40 hex> to require its exact source.json.
-Suite -ExpectedSha <sha>: installed IA maps with meshes (120s) alongside -FullMatch on PS/Shore.
-FullMatch waits for PostGame, not a time-window win. The limit + 180 s is a failure watchdog only.
-Speed is for diagnostics. Acceptance runs stay at 1x.
Results: <Out>/<map>-<name>-<date>/run-NN.
Every run gets its own LOCALAPPDATA with the navmesh of this checkout and no learned memory, so runs are independent and
the live Memory/Navmesh are never touched. It refuses to start next to a running game and stops only its own process.
#>
[CmdletBinding()]
param(
	[Parameter(Mandatory)][string]$Build,
	[Parameter(Mandatory, ParameterSetName='Map')][ValidatePattern('^(PS|IA)/\w+$')][string]$Map,
    [Parameter(Mandatory, ParameterSetName='Suite')][switch]$Suite,
    [Parameter(ParameterSetName='Map')][switch]$FullMatch,
	[ValidateRange(1, 10)][int]$Runs = 1,
	[ValidateRange(60, 7200)][int]$Seconds = 645,
	[ValidatePattern('^[\w-]+$')][string]$Name = 'base',
	[string[]]$Set = @(),
	[string[]]$Bots = @('6 normal', '6 veteran', '3 elite'),
	[string]$Game = 'E:/Steam/steamapps/common/Crysis',
	[string]$Out = 'E:/WarsBots/Matches',
    [ValidateRange(1, 6)][int]$Parallel = 6,
    [ValidateRange(1, 8)][int]$Speed = 1,
    [ValidateRange(1, 65535)][int]$Port = 46180,
	[string]$ExpectedSha
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
$pair = & "$PSScriptRoot/Read-MatchBuild.ps1" $Build $ExpectedSha
if ($Suite -or $FullMatch) {
    if (!$ExpectedSha) { throw 'Supply -ExpectedSha from a successful WarsBots CI run' }
    $runId = $pair.ci.run
    if ($runId -notmatch '^\d+$') { throw 'Expected a numeric Actions run ID' }
    $ci = & gh api "repos/Madd3st/crymp-client/actions/runs/$runId" | ConvertFrom-Json
    if ($LASTEXITCODE -or $ci.name -ne 'WarsBots CI' -or $ci.conclusion -ne 'success' -or
        $ci.head_sha -ne $ExpectedSha -or $ci.run_attempt -ne $pair.ci.attempt -or $ci.event -ne 'push') {
        throw 'Full matches require the current successful push artifact for the exact SHA'
    }
}

if ($FullMatch -and $Map -notlike 'PS/*') { throw '-FullMatch requires Power Struggle' }
if (!$pair.ci) { Write-Warning 'Legacy pair. File checksums match but the build revision is unknown.' }
$exe = (Resolve-Path -LiteralPath (Join-Path $Build 'CryMP-Server64.exe')).Path
$Game = (Resolve-Path -LiteralPath $Game).Path
$checkout = git -C $repo rev-parse HEAD
if ($LASTEXITCODE) { throw 'Cannot identify the QA checkout' }
$changes = @(git -C $repo status --porcelain)
if ($LASTEXITCODE) { throw 'Cannot identify local changes' }
$launcherHash = (Get-FileHash -LiteralPath $PSCommandPath).Hash
foreach ($b in $Bots) { if ($b -notmatch '^\d+ (beginner|normal|veteran|elite)$') { throw "Bad -Bots entry '$b'" } }
$botCount = ($Bots | ForEach-Object { [int]($_.Split(' ')[0]) } | Measure-Object -Sum).Sum
$stamp = "$($Speed)x-" + (Get-Date -Format 'yyyyMMdd-HHmmss-fff')
$series = $Out
$groups = [Collections.Generic.List[object]]::new()
$queue = [Collections.Queue]::new()
$live = [Collections.Generic.List[object]]::new()
$problems = [Collections.Generic.List[string]]::new()

function Add-MatchGroup([string]$mapName, [int]$duration, [int]$repeat, [bool]$full, [string[]]$overrides) {
    $type, $levelName = $mapName.Split('/')
    $mesh = @(Get-ChildItem -LiteralPath "$repo/Tools/RecastBake/meshes" -File -Filter "$levelName.*")
    if (!$mesh.Count) { Write-Warning "No navmesh for $levelName. Bots use the fallback graph." }
    $basePort = $Port + $queue.Count
    $settings = [ordered]@{ sv_bind='127.0.0.1'; sv_lanonly=1; sv_port=$basePort; wb_maxbots=15; wb_probe_local_test=1 }
    foreach ($line in Get-Content -LiteralPath "$PSScriptRoot/Matches/$($type.ToLower()).cfg") {
        if ($line -match '^(\w+)\s+(\S+)$') { $settings[$Matches[1]] = $Matches[2] }
    }
    foreach ($setting in $overrides) {
        if ($setting -notmatch '^(wb_\w+)=(-?[\d.]+)$') { throw "-Set expects wb_name=number, got '$setting'" }
        if ($Matches[1] -eq 'wb_qa_time_scale') { throw 'Use -Speed to set wb_qa_time_scale' }
        $settings[$Matches[1]] = $Matches[2]
    }
    if ($full -and ($settings['wb_ps_events'] -ne 1 -or [double]$settings['g_timelimit'] -le 0)) {
        throw 'Full PS needs native result telemetry and a positive game time limit'
    }
    if ($Speed -gt 1) { $settings['sv_DedicatedMaxRate'] = 1000 }
    $end = if ($full) { [int]([double]$settings.g_timelimit * 60 + 180) } else { $duration }
    $root = (New-Item -ItemType Directory -Path (Join-Path $series "$levelName-$Name-$stamp")).FullName
    [ordered]@{
        schema=2; map=$mapName; name=$Name; build=$exe; server_sha256=$pair.server_sha256
        client_sha256=$pair.client_sha256; ci=$pair.ci; checkout=$checkout; dirty=($changes.Count -gt 0)
        mesh=@($mesh | ForEach-Object { @{file=$_.Name; sha256=(Get-FileHash -LiteralPath $_.FullName).Hash} })
        initial_memory='empty'; settings=$settings; bots=$Bots; seconds=$(if (!$full) { $duration }); full=$full
        launcher_sha256=$launcherHash; speed=$Speed; parallel=$Parallel
    } | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath "$root/match.json" -Encoding utf8
    $group = @{root=$root; map=$mapName; ps=($type -eq 'PS'); full=$full; end=$end; settings=$settings; mesh=$mesh}
    $groups.Add($group)
    for ($i=1; $i -le $repeat; $i++) {
        $run = Join-Path $root ('run-{0:00}' -f $i)
        $data = "$run/LocalAppData"
        New-Item -ItemType Directory -Path "$data/WarsBots/Navmesh", "$run/Logs" | Out-Null
        $queue.Enqueue(@{
            group=$group; run=$run; data=$data; label="$mapName run $i"; port=($basePort + $i - 1)
            log="$run/Logs/server.log"; trace="$data/WarsBots/Logs/server.bots.log"
            process=$null; problem=$null; native=$null; elapsed=0.0; moved=0.0; offset=0L; partial=''
            samples=[Collections.Queue]::new(); measured=$null; tailSpeed=$null
        })
    }
}

if ($Suite) {
    $levels = @(Get-ChildItem "$repo/Tools/RecastBake/meshes" -File -Filter '*.navmesh' |
        Where-Object { Test-Path -LiteralPath "$Game/Game/Levels/Multiplayer/IA/$($_.BaseName)/level.pak" } |
        Sort-Object @{Expression={$_.BaseName -ne 'Steelmill'}},BaseName)
    if (!$levels.Count) { throw 'No installed IA levels with a baked mesh' }
    $series = (New-Item -ItemType Directory -Path (Join-Path $Out "Suite-$Name-$stamp")).FullName
    # Admit Shore alongside the first IA, including with just two slots.
    Add-MatchGroup "IA/$($levels[0].BaseName)" 120 1 $false @()
    Add-MatchGroup PS/Shore 0 $Runs $true $Set
    foreach ($ia in ($levels | Select-Object -Skip 1)) { Add-MatchGroup "IA/$($ia.BaseName)" 120 1 $false @() }
    # Keep one long Shore match in the first wave, then fill slots with short IA windows.
    $planned = $queue.ToArray()
    $queue.Clear()
    $queue.Enqueue($planned[0])
    $queue.Enqueue($planned[1])
    foreach ($job in ($planned | Select-Object -Skip 2 | Sort-Object { $_.group.ps },port)) { $queue.Enqueue($job) }
} else {
    Add-MatchGroup $Map $Seconds $Runs ([bool]$FullMatch) $Set
}

function Assert-NoForeignGame {
    $owned = @($live | Where-Object { $_.process -and !$_.process.HasExited } | ForEach-Object { $_.process.Id })
    $busy = @(Get-Process -ErrorAction SilentlyContinue | Where-Object {
        $_.ProcessName -match '^(CryMP|Crysis|DedicatedServer)' -and $_.Id -notin $owned
    })
    if ($busy.Count) { throw "Game or server already running (pid $($busy.Id -join ', ')); nothing stopped" }
}

# Windows 11 ignores timeBeginPeriod for a process without a visible window: Sleep(1) then takes about 8 ms and
# an 8x game frame grows from 31 to 62 ms. Opt this server out of timer and execution-speed throttling.
Add-Type -Namespace WarsBotsQA -Name Power -MemberDefinition @'
[StructLayout(LayoutKind.Sequential)] public struct Throttling { public uint Version, ControlMask, StateMask; }
[DllImport("kernel32.dll", SetLastError=true)]
public static extern bool SetProcessInformation(IntPtr process, int infoClass, ref Throttling state, int size);
'@
function Disable-TimerThrottling($process) {
    $state = New-Object WarsBotsQA.Power+Throttling
    $state.Version = 1; $state.ControlMask = 5; $state.StateMask = 0
    if (![WarsBotsQA.Power]::SetProcessInformation($process.Handle, 4, [ref]$state, 12)) {
        Write-Warning "Timer throttling stays on (error $([Runtime.InteropServices.Marshal]::GetLastWin32Error())). Check QA GAME FRAME."
    }
}

function Start-Match($m) {
    $g = $m.group
    if (!(Test-Path -LiteralPath "$Game/Game/Levels/Multiplayer/$($g.map)")) { throw "Map $($g.map) is not installed" }
    $current = & "$PSScriptRoot/Read-MatchBuild.ps1" $Build $ExpectedSha
    if ($current.server_sha256 -ne $pair.server_sha256 -or $current.client_sha256 -ne $pair.client_sha256) {
        throw 'Game binaries changed between runs'
    }
    $g.mesh | Copy-Item -Destination "$($m.data)/WarsBots/Navmesh"
    if ($m.port -gt 65535) { throw "Invalid UDP port $($m.port)" }
    $udp = [Net.NetworkInformation.IPGlobalProperties]::GetIPGlobalProperties().GetActiveUdpListeners()
    if ($m.port -in $udp.Port) { throw "UDP $($m.port) is in use" }

    $si = [Diagnostics.ProcessStartInfo]::new($exe)
    $si.WorkingDirectory = $Game; $si.UseShellExecute = $false; $si.CreateNoWindow = $true
    $si.EnvironmentVariables['LOCALAPPDATA'] = (Resolve-Path -LiteralPath $m.data).Path
    $si.EnvironmentVariables.Remove('WARSBOTS_QA_PASSWORD')
    $launch = foreach ($key in $g.settings.Keys) {
        if ($key -eq 'sv_port') { "+sv_port $($m.port)" } else { "+$key $($g.settings[$key])" }
    }
    $launch += "+map multiplayer/$($g.map.ToLower())"
    foreach ($b in $Bots) { $launch += "+wb_add $b" }
    if ($Speed -gt 1) {
        $bytes = [byte[]]::new(24)
        $rng = [Security.Cryptography.RandomNumberGenerator]::Create()
        try { $rng.GetBytes($bytes) } finally { $rng.Dispose() }
        $si.EnvironmentVariables['WARSBOTS_QA_PASSWORD'] = [BitConverter]::ToString($bytes).Replace('-', '')
        $launch += "+wb_qa_time_scale $Speed"
    }
    $launch += '+wb_status'
    $si.Arguments = ('-dir "{0}" -headless -logfile "{1}" ' -f $Game,$m.log) + ($launch -join ' ')
    Assert-NoForeignGame
    Write-Host "$($m.label) $($Speed)x UDP $($m.port)"
    # The queue owns this Process object before Start, even if Ctrl+C arrives inside Start.
    $m.process = [Diagnostics.Process]::new()
    $m.process.StartInfo = $si
    $m.clock = [Diagnostics.Stopwatch]::StartNew()
    try {
        if (!$m.process.Start()) { throw 'Server failed to start' }
    } catch {
        $m.process.Dispose()
        $m.process = $null
        throw
    } finally { $si.EnvironmentVariables.Remove('WARSBOTS_QA_PASSWORD') }
    $m.pid = $m.process.Id
    if (!$m.process.HasExited) { Disable-TimerThrottling $m.process }
}

function Get-TraceTime([string]$path) {
	# the server keeps the file open: read the tail with sharing
	if (!(Test-Path -LiteralPath $path)) { return 0 }
	$f = [IO.File]::Open($path, 'Open', 'Read', 'ReadWrite')
	try {
		$n = [int][Math]::Min(65536, $f.Length); [void]$f.Seek(-$n, 'End')
		$buf = New-Object byte[] $n; $n = $f.Read($buf, 0, $n)
		$tail = [Text.Encoding]::UTF8.GetString($buf, 0, $n)
        $m = [regex]::Matches($tail, '(?m)^(\d+\.\d+) [^\n]*\n')
		if ($m.Count) { return [double]::Parse($m[$m.Count - 1].Groups[1].Value, [Globalization.CultureInfo]::InvariantCulture) }
		return 0
	} finally { $f.Dispose() }
}

function Read-ServerEvents($m) {
    if (!(Test-Path -LiteralPath $m.log)) { return }
    $f = [IO.File]::Open($m.log, 'Open', 'Read', 'ReadWrite')
    try {
        # Keep partial lines for the next poll. A burst of logging must not hide a PS result or reset.
        [void]$f.Seek([long]$m.offset, 'Begin')
        $reader = [IO.StreamReader]::new($f)
        try {
            $text = $m.partial + $reader.ReadToEnd()
            $m.offset = $f.Position
        } finally { $reader.Dispose() }
        $cut = $text.LastIndexOf([char]10) + 1
        $m.partial = $text.Substring($cut)
        $lines = $text.Substring(0,$cut)
        if ($m.group.ps -and $lines -match '(?m)\[WarsBots\] PS RESULT winner=[012] reason=[12] hq1=\S+ hq2=\S+\r?$') {
            $m.native = $Matches[0].Trim()
        }
        if ($Speed -gt 1) {
            foreach ($event in [regex]::Matches($lines,'(?m)\[WarsBots\] QA TIME SCALE ([^\r\n]+)')) {
                if ($event.Groups[1].Value.Trim() -ne "requested=$Speed.000 actual=$Speed.000" -or $m.confirmed) {
                    throw 'QA time scale refused, changed or reset'
                }
                $m.confirmed = $true
            }
        }
    } finally { $f.Dispose() }
}

function Update-Match($m) {
    if ($m.process.HasExited) { throw "server exited with $($m.process.ExitCode) at $($m.elapsed) s" }
    if ($m.group.ps -or $Speed -gt 1) { Read-ServerEvents $m }
    $t = Get-TraceTime $m.trace
    $now = $m.clock.Elapsed.TotalSeconds
    if ($t -gt $m.elapsed) { $m.moved = $now }
    elseif ($t -lt $m.elapsed - 60) { throw "level restarted after $($m.elapsed) s" }
    elseif ($now - $m.moved -gt 150) { throw "no progress for 150 s at $t s" }
    $m.elapsed = [Math]::Max([double]$t, $m.elapsed)
    if ($Speed -gt 1) {
        if (!$m.confirmed -and $t -gt 10) { throw 'No QA time scale confirmation' }
        if ($m.confirmed -and $t -gt 0) {
            # Ignore loading. Check a rolling 30-game-second window as well as the
            # whole observation so a temporary or late slowdown cannot hide in the mean.
            $point = @{game=$t; wall=$now}
            if (!$m.first) { $m.first = $point }
            $m.samples.Enqueue($point)
            while ($m.samples.Peek().game -lt $t - 30) { $m.lastBefore = $m.samples.Dequeue() }
            if ($now -gt $m.first.wall) {
                $tail = if ($m.lastBefore) { $m.lastBefore } else { $m.first }
                $m.measured = ($t - $m.first.game) / ($now - $m.first.wall)
                $m.tailSpeed = ($t - $tail.game) / ($now - $tail.wall)
                if ($m.lastBefore -and [Math]::Abs($m.tailSpeed - $Speed) -gt 0.1*$Speed) {
                    throw "Speed outside 10% of $($Speed)x at $t s (window $($m.tailSpeed))"
                }
            }
        }
    }
    if (!$m.native -and $m.group.full -and $t -gt $m.group.end) { throw 'No native game end after the time limit' }
    if (!$m.native -and ($m.group.full -or $t -lt $m.group.end)) { return $false }
    if ($Speed -gt 1) {
        if (!$m.confirmed -or !$m.first -or $t - $m.first.game -lt [Math]::Min(30.0, $t * 0.5) -or $now -le $m.first.wall) {
            throw 'Insufficient timing evidence for accelerated run'
        }
        if ([Math]::Abs($m.measured - $Speed) -gt 0.1*$Speed) {
            throw "Speed outside 10% of $($Speed)x (overall $($m.measured), final $($m.tailSpeed))"
        }
    }
    return $true
}

function Stop-Match($m) {
    if ($m.process -and !$m.process.HasExited) {
        try { $m.process.Kill() } catch { if (!$m.process.HasExited) { throw } }
        if (!$m.process.WaitForExit(10000)) { throw "Server $($m.pid) did not stop" }
    }
}

function Save-Execution($m, [switch]$Pending) {
    [ordered]@{
        problem=$(if ($Pending -and !$m.problem) { 'Trace validation pending' } else { $m.problem })
        native=$m.native; elapsed=$m.elapsed; pid=$m.pid; port=$m.port
        speed=$Speed; measured_speed=$m.measured; final_speed=$m.tailSpeed
    } | ConvertTo-Json | Set-Content -LiteralPath "$($m.run)/execution.json" -Encoding utf8
}

function Complete-Match($m) {
    if ($Speed -gt 1 -and !$m.problem) { Read-ServerEvents $m }
    if (!(Test-Path -LiteralPath $m.trace)) { throw 'no bot trace' }
    Copy-Item -LiteralPath $m.trace -Destination "$($m.run)/Logs/server.bots.log"
    $status = Select-String -LiteralPath $m.trace -Pattern 'gate=\d+ levelReady=\d+ bots=\d+/\d+' | Select-Object -First 1
    if ($status) { Write-Host $status.Line } else { Write-Warning 'No explicit server status in bot trace' }
    if (!(Select-String -LiteralPath $m.trace -SimpleMatch ' created EntityId=' -Quiet)) { throw 'no bots were created' }
    if ($m.group.full) {
        if (!$m.native) { throw 'Missing native result' }
        if (!(Select-String -LiteralPath $m.trace -Quiet -Pattern "gate=1 levelReady=1 bots=$botCount/$botCount\b")) {
            throw "No server-ready marker for $botCount bots"
        }
    }
}

$finished = [Collections.Generic.List[object]]::new()
try {
    while ($queue.Count -or $live.Count) {
        while ($queue.Count -and $live.Count -lt $Parallel) {
            $m = $queue.Dequeue()
            $live.Add($m)
            try { Start-Match $m }
            catch { $m.problem = $_.Exception.Message }
        }
        Start-Sleep -Milliseconds 250
        foreach ($m in $live.ToArray()) {
            if (!$m.problem) {
                try { if (!(Update-Match $m)) { continue } }
                catch { $m.problem = $_.Exception.Message }
            }
            try { Stop-Match $m }
            catch {
                $m.problem = $_.Exception.Message
                Save-Execution $m
                throw
            }
            if ($m.process) { $m.process.Dispose() }
            $finished.Add($m)
            [void]$live.Remove($m)
            Save-Execution $m -Pending
        }
    }
} finally {
    foreach ($m in $live) {
        try { Stop-Match $m } catch { Write-Warning $_ }
    }
    foreach ($m in $live) {
        if (!$m.problem) { $m.problem = 'Interrupted while running' }
        Save-Execution $m
    }
}

# Defer large trace copies and offline reports until no server needs the polling loop.
foreach ($m in $finished) {
    try { Complete-Match $m }
    catch { if (!$m.problem) { $m.problem = $_.Exception.Message } }
    Save-Execution $m
    if ($m.problem) {
        $problems.Add("$($m.label) $($m.problem)")
        Write-Warning $problems[-1]
    }
}

function Write-MatchReports($g) {
    $root = $g.root
    & python -B "$repo/Tools/OfflineCheck/match_summary.py" $root
    if ($LASTEXITCODE) { $problems.Add("Match summary failed in $root") }
    $dirs = @(Get-ChildItem -LiteralPath $root -Directory -Filter 'run-*' |
        Where-Object { Test-Path -LiteralPath "$($_.FullName)/Logs/server.bots.log" } | ForEach-Object FullName)
    if (!$dirs.Count) { return }
    if ($g.ps) {
        & python -B "$repo/Tools/OfflineCheck/ride_report.py" @dirs --output "$root/rides.json"
        if ($LASTEXITCODE) { $problems.Add("Vehicle report failed in $root") }
        & python -B "$repo/Tools/OfflineCheck/order_report.py" @dirs --json "$root/orders.json" --end $g.end
        if ($LASTEXITCODE) { $problems.Add("Order report failed in $root") }
    }
    $logs = @($dirs | ForEach-Object { "$_/Logs/server.bots.log" })
    & python -B "$repo/Tools/wb_ai_metrics.py" @logs --output "$root/bots.json"
    if ($LASTEXITCODE) { $problems.Add("AI metrics failed in $root") }
    Write-Host "Results ($($Speed)x): $root"
    if ($g.settings['wb_qa_motion'] -in '1','2','3','4','5','6') {
        & python -B "$repo/Tools/OfflineCheck/motion_range.py" --mode $g.settings['wb_qa_motion'] @dirs
        if ($LASTEXITCODE) { $problems.Add("Missing physical recovery or shore crossing in $root") }
    }
}

foreach ($g in $groups) {
    try { Write-MatchReports $g } catch { $problems.Add($_.Exception.Message) }
}
if ($Suite) {
    $problems | Set-Content -LiteralPath "$series/issues.txt" -Encoding utf8
    & python -B "$repo/Tools/OfflineCheck/match_summary.py" $series
    if ($LASTEXITCODE) { $problems.Add("Incomplete suite. See $series/Match.md") }
}
if ($problems.Count) { throw ($problems -join [Environment]::NewLine) }
