# Packs one CI build (matched client and server) with the navmesh and the launcher from Tools/TestBuild into a zip.
param([Parameter(Mandatory)][string]$Build, [Parameter(Mandatory)][string]$Out)
$ErrorActionPreference = 'Stop'
$tools = $PSScriptRoot
$sha = (Get-Content -Raw -LiteralPath "$Build/source.json" | ConvertFrom-Json).sha
if ($sha -notmatch '^[0-9a-f]{40}$') { throw "No commit SHA in $Build/source.json" }
$name = "CryBots-test-$($sha.Substring(0, 8))"
$dir = Join-Path $Out $name
if (Test-Path -LiteralPath $dir) { throw "Already exists: $dir" }
New-Item -ItemType Directory -Force "$dir/Data/WarsBots/Navmesh" | Out-Null
foreach ($exe in 'CryMP-Client64.exe', 'CryMP-Server64.exe') {
	$hash = (Get-FileHash -LiteralPath "$Build/$exe").Hash
	if (-not (Select-String -LiteralPath "$Build/sha256.txt" -SimpleMatch $hash -Quiet)) { throw "$exe does not match sha256.txt" }
	Copy-Item -LiteralPath "$Build/$exe" $dir
}
Copy-Item "$tools/TestBuild/*" $dir
Copy-Item "$tools/RecastBake/meshes/Shore.*" "$dir/Data/WarsBots/Navmesh"
Copy-Item -LiteralPath "$tools/../LICENSE.md" $dir -ErrorAction SilentlyContinue
Compress-Archive -LiteralPath $dir -DestinationPath "$dir.zip"
Get-Item -LiteralPath "$dir.zip" | Select-Object FullName, Length
