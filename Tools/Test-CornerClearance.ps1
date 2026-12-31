param([string]$Out='units/corner-clearance')
$ErrorActionPreference='Stop'
Push-Location (Join-Path $PSScriptRoot '..')
try {
    if (!(Get-Command cl.exe -ErrorAction SilentlyContinue)) {
        $vs = & "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe" -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if (!$vs) { throw 'MSVC x64 required' }
        & "$vs/Common7/Tools/Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
    }
    New-Item -ItemType Directory -Force $Out | Out-Null
    $Out=(Resolve-Path -LiteralPath $Out).Path
    & cl.exe /nologo /std:c++17 /O2 /EHsc /I Code Tests/BotCornerClearanceTests.cpp "/Fo:$Out/" "/Fe:$Out/geometry.exe"
    if ($LASTEXITCODE) {throw 'compile geometry'}
    & "$Out/geometry.exe"
    if ($LASTEXITCODE) {throw 'geometry'}
    & python -B Tests/test_bot_corner_clearance_caller.py --out "$Out/caller"
    if ($LASTEXITCODE) {throw 'caller'}
    $detour=@('/DDT_VIRTUAL_QUERYFILTER','/IThirdParty/recastnavigation/Detour/Include','Code/CryGame/Bots/BotNavMeshCore.cpp') + @(Get-ChildItem ThirdParty/recastnavigation/Detour/Source/*.cpp | ForEach-Object FullName)
    & cl.exe /nologo /std:c++17 /O2 /EHsc /I Code @detour Tools/OfflineCheck/CornerClearanceReplay.cpp "/Fo:$Out/" "/Fe:$Out/CornerClearanceReplay.exe"
    if ($LASTEXITCODE) {throw 'compile replay'}
    $objects = @(Get-ChildItem -LiteralPath $Out -File | Where-Object { $_.Name -eq 'BotNavMeshCore.obj' -or $_.Name -like 'Detour*.obj' } | ForEach-Object FullName)
    & cl.exe /nologo /std:c++17 /O2 /EHsc /I Code /DDT_VIRTUAL_QUERYFILTER /IThirdParty/recastnavigation/Detour/Include Tests/BotNavMeshWaterTests.cpp @objects "/Fo:$Out/" "/Fe:$Out/water.exe"
    if ($LASTEXITCODE) {throw 'compile water fixtures'}
    & "$Out/water.exe"
    if ($LASTEXITCODE) {throw "water, projection or height fixture ($LASTEXITCODE)"}
} finally {Pop-Location}
