# Run from the repository root in an MSVC developer shell.
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force units | Out-Null
$src = Get-ChildItem ThirdParty/Lua/src/*.c -Exclude luac.c,print.c | ForEach-Object FullName
& cl.exe /nologo /Fo:units/ /Fe:units/qa-lua.exe @src
if ($LASTEXITCODE) { throw 'Lua test interpreter build failed' }
& ./units/qa-lua.exe Tests/PSDamage.lua
if ($LASTEXITCODE) { throw 'PS damage routing failed' }
& ./units/qa-lua.exe Tests/PSScores.lua
if ($LASTEXITCODE) { throw 'PS scores failed' }
& python Tests/test_bot_registration_caller.py
if ($LASTEXITCODE) { throw 'PS registration caller failed' }
