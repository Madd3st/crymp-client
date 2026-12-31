# Engine-free subset. Keep compiler outputs out of the sources.
param([string]$ReplayTrace, [string]$MeshDir='Tools/RecastBake/meshes')
$ErrorActionPreference = 'Stop'
Push-Location (Join-Path $PSScriptRoot '..')
try {
    if (!(Get-Command cl.exe -ErrorAction SilentlyContinue)) {
        $vs = & "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe" -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if (!$vs) { throw 'MSVC x64 required' }
        & "$vs/Common7/Tools/Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
    }
    New-Item -ItemType Directory -Force units | Out-Null
    $detour = @('/DDT_VIRTUAL_QUERYFILTER','/IThirdParty/recastnavigation/Detour/Include','Code/CryGame/Bots/BotNavMeshCore.cpp') + @(Get-ChildItem ThirdParty/recastnavigation/Detour/Source/*.cpp | ForEach-Object FullName)
    if ($ReplayTrace) {
        & cl.exe /nologo /std:c++17 /O2 /EHsc /I Code @detour Tools/OfflineCheck/PathReplay.cpp /Fo:units/ /Fe:units/PathReplay.exe
        if ($LASTEXITCODE) { throw 'compile PathReplay' }
        & python Tools/OfflineCheck/path_replay.py $ReplayTrace $MeshDir units/PathReplay.exe
        if ($LASTEXITCODE) { throw 'path replay' }
        return
    }
    & python -B Tests/test_bot_ride_reports.py
    if ($LASTEXITCODE) { throw 'ride reports' }
    & ./Tools/Test-PSDamage.ps1
    & ./Tests/Test-MatchBuild.ps1
    foreach ($t in 'BotPerception','BotBoatDriver','BotLadder','BotUnstick','BotTrapWatchdog','BotTeamOrders','BotStickyOrders','BotPsHold','BotSubSwim','BotMoveTraceEligibility','BotNavMeshCore','BotAdmin','BotPanelView') {
        $extra = @()
        if ($t -eq 'BotPerception') { $extra = @('/Dnear=') }
        if ($t -eq 'BotPanelView') { $extra = @('/utf-8') }
        $inputs = @()
        if ($t -in 'BotNavMeshCore','BotSubSwim') {
            $extra = $detour
            $m = 'Tools/RecastBake/meshes'
            if ($t -eq 'BotNavMeshCore') { $inputs = @("$m/Steelmill.navmesh","$m/Steelmill.navmesh","$m/Steelmill.links.txt","$m/Shore.navmesh","$m/Shore.links.txt") }
        }
        & cl.exe /nologo /std:c++17 /EHsc /I . /I Code "Tests/${t}Tests.cpp" @extra /Fo:units/ "/Fe:units/$t.exe"
        if ($LASTEXITCODE) { throw "compile $t" }
        & "units/$t.exe" @inputs
        if ($LASTEXITCODE) { throw "run $t" }
    }
    foreach ($test in 'brain_modules','order_report','approach_report','ps_squads_wiring','shore_episodes','ps_driver_revive_caller','ps_respawn_caller','stale_visible_caller','trap_resort_wiring','step_caller','perception_caller','unstick_wiring','ps_hold_wiring','ps_hold_arrival_caller','sub_swim_caller','boarding_look_caller','swim_input_caller','sub_exit_wiring','ladder_caller','ladder_physics_exit_caller','shore_ladder_queue_caller','sub_exit_queue_caller','panel_pointer_caller') {
        $options = @()
        if ($test -eq 'ladder_caller') { $options = @('--new','WORKTREE') }
        & python -B "Tests/test_bot_$test.py" @options
        if ($LASTEXITCODE) { throw $test }
    }
} finally { Pop-Location }
