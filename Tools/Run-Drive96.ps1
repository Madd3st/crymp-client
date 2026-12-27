# Local PS Shore driving range. One fresh map per attempt, no shared vehicles.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Build,
    [ValidateRange(1,10)][int]$Runs=3,
    [switch]$Original,
    [ValidateSet('Clear','Pedestrian','Parked','Boat243')][string]$Scenario='Clear',
    [string]$Out='E:/WarsBots/Matches',
    [int]$Port=46177
)
$ErrorActionPreference='Stop'
if ($Original -and $Scenario -ne 'Clear') { throw 'Original steering is only available for Clear' }
$mode=if ($Original) {2} elseif ($Scenario -eq 'Pedestrian') {3} elseif ($Scenario -eq 'Parked') {4} elseif ($Scenario -eq 'Boat243') {5} else {1}
$name="drive96-$mode-"+[guid]::NewGuid().ToString('N').Substring(0,8)
& "$PSScriptRoot/Run-Match.ps1" -Map PS/Shore -Build $Build -Runs $Runs -Seconds 130 -Bots '2 normal' -Name $name -Out $Out -Port $Port -Set @('wb_bot_ps_sticky=1','wb_ps_vehicles=1',"wb_qa_drive96=$mode")
$root=Get-Item -Path "$Out/Shore-$name-*"
& python -B "$PSScriptRoot/OfflineCheck/drive96.py" $root.FullName
if ($LASTEXITCODE) { throw "Incomplete or unsuccessful driving range. See $root/drive96.json" }
