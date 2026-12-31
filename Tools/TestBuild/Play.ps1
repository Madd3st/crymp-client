# Interactive play uses the native server console. ServerOnly is a headless smoke test.
param(
	[string]$Game,          # Crysis folder; found through Steam or asked once
	[int]$Bots = 13,        # with one player this makes 7 against 7
	[ValidateSet('beginner','normal','veteran','elite')][string]$Skill = 'normal',
	[int]$Port = 64087,
	[switch]$ServerOnly     # no game window: wait until the bots are in, report and stop
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$data = Join-Path $here 'Data'
$saved = Join-Path $data 'game-folder.txt'
$pidFile = Join-Path $data 'server.pid'
$serverExe = Join-Path $here 'CryMP-Server64.exe'
$clientExe = Join-Path $here 'CryMP-Client64.exe'
$serverLog = Join-Path $here 'Logs/server.log'

function Test-Game([string]$Path) { $Path -and (Test-Path -LiteralPath (Join-Path $Path 'Bin64/CrySystem.dll')) -and (Test-Path -LiteralPath (Join-Path $Path 'Game/Levels')) }

function Find-Game {
	if ($Game) { if (Test-Game $Game) { return $Game }; throw "В папке нет 64-битной Crysis: $Game" }
	if (Test-Path -LiteralPath $saved) { $p = (Get-Content -LiteralPath $saved -Encoding UTF8 -TotalCount 1); if (Test-Game $p) { return $p } }
	$steam = (Get-ItemProperty 'HKCU:/Software/Valve/Steam' -ErrorAction SilentlyContinue).SteamPath
	if ($steam) {
		$libraries = @($steam)
		$vdf = Join-Path $steam 'steamapps/libraryfolders.vdf'
		if (Test-Path -LiteralPath $vdf) { $libraries += [regex]::Matches((Get-Content -LiteralPath $vdf -Raw -Encoding UTF8), '"path"\s+"([^"]+)"') | ForEach-Object { $_.Groups[1].Value.Replace('\\', '\') } }
		foreach ($l in $libraries) { $p = Join-Path $l 'steamapps/common/Crysis'; if (Test-Game $p) { return $p } }
	}
	Add-Type -AssemblyName System.Windows.Forms
	$dialog = New-Object System.Windows.Forms.FolderBrowserDialog
	$dialog.Description = 'Укажите папку Crysis (в ней лежат Bin64 и Game)'
	if ($dialog.ShowDialog() -eq 'OK' -and (Test-Game $dialog.SelectedPath)) { return $dialog.SelectedPath }
	throw 'Не нашёл 64-битную Crysis 2007. Запустите ещё раз и укажите папку, где лежат Bin64 и Game.'
}

function Start-Game([string]$Exe, [string]$Arguments, [bool]$Hidden, [string]$LocalData) {
	$info = New-Object System.Diagnostics.ProcessStartInfo $Exe, $Arguments
	$info.WorkingDirectory = $gameDir; $info.UseShellExecute = $false; $info.CreateNoWindow = $Hidden
	if ($LocalData) { $info.EnvironmentVariables['LOCALAPPDATA'] = $LocalData }
	[System.Diagnostics.Process]::Start($info)
}

# Only a server started from this very folder may be stopped.
function Stop-OwnServer([int]$Id) {
	$p = Get-Process -Id $Id -ErrorAction SilentlyContinue
	if ($p -and $p.Path -eq (Get-Item -LiteralPath $serverExe).FullName) { Stop-Process -Id $Id -Force; $p.WaitForExit(5000) | Out-Null }
}

$server = $null
try {
	New-Item -ItemType Directory -Force $data, (Join-Path $here 'Logs') | Out-Null
	$gameDir = (Resolve-Path -LiteralPath (Find-Game)).ProviderPath
	Set-Content -LiteralPath $saved -Value $gameDir -Encoding UTF8
	if (Test-Path -LiteralPath $pidFile) { Stop-OwnServer ([int](Get-Content -LiteralPath $pidFile)) }
	if (Get-NetUDPEndpoint -LocalPort $Port -ErrorAction SilentlyContinue) { throw "Порт $Port занят другой программой. Закройте другой сервер Crysis и повторите." }
	Remove-Item -LiteralPath $serverLog -ErrorAction SilentlyContinue

	$settings = Get-Content -LiteralPath (Join-Path $here 'settings.cfg') | Where-Object { $_ -match '^\w+\s+\S+$' } | ForEach-Object { "+$_" }
	$arguments = "-dir `"$gameDir`" -root `"$data/Server`" -logfile `"$serverLog`" +sv_bind 127.0.0.1 +sv_lanonly 1 +sv_port $Port $settings +map multiplayer/ps/shore +wb_add $Bots $Skill"
	if ($ServerOnly) { $arguments = "-headless $arguments" }
	if ($arguments.Length + $serverExe.Length -gt 2000) { throw 'Слишком длинный путь к папке. Распакуйте архив ближе к корню диска, например в C:/CryBots.' }
	Write-Host 'Запускаю сервер с ботами, это около 15 секунд...'
	$server = Start-Game $serverExe $arguments $ServerOnly.IsPresent $data
	Set-Content -LiteralPath $pidFile -Value $server.Id

	$deadline = (Get-Date).AddSeconds(120)
	while ($true) {
		if ($server.HasExited) { throw "Сервер закрылся сам, код $($server.ExitCode). Подробности: $serverLog" }
		if ((Test-Path -LiteralPath $serverLog) -and (Select-String -LiteralPath $serverLog -Pattern "FRAME avg=.* bots=$Bots " -Quiet)) { break }
		if ((Get-Date) -gt $deadline) { throw "Боты не появились за две минуты. Подробности: $serverLog" }
		Start-Sleep -Milliseconds 500
	}
	Write-Host "Готово, ботов: $Bots. Панель управления в игре: F9."
	if (-not $ServerOnly) {
		Write-Host 'Команды сервера вводите в отдельном окне Crysis. Для перезапуска раунда введите sv_restart.'
		Write-Host 'Не закрывайте это окно, пока играете.'
		$client = Start-Game $clientExe "-dir `"$gameDir`" -dx9 -logfile `"$here/Logs/client.log`" +wb_net_ext 1 +connect 127.0.0.1:$Port" $false ''
		$client.WaitForExit()
		if ($client.ExitCode -ne 0) { Write-Host "Игра закрылась с ошибкой ($($client.ExitCode)). Пришлите папку Logs."; Read-Host 'Enter - закрыть' | Out-Null }
	}
} catch {
	Write-Host $_.Exception.Message -ForegroundColor Red
	if ($ServerOnly) { exit 1 }
	Read-Host 'Enter - закрыть' | Out-Null
} finally {
	if ($server) { Stop-OwnServer $server.Id; Remove-Item -LiteralPath $pidFile -ErrorAction SilentlyContinue }
}
