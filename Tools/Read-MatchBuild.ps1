# Read the pair from one extracted CI artifact. Do not infer the game revision from
# the folder name or the working copy that happens to run the analysis scripts.
param([Parameter(Mandatory)][string]$Build, [string]$ExpectedSha)
$ErrorActionPreference = 'Stop'
$manifest = Join-Path $Build 'sha256.txt'
$hashes = @{}
foreach ($line in Get-Content -LiteralPath $manifest) {
    if (!$line.Trim()) { continue }
    if ($line -notmatch '^([0-9a-f]{64})\s+(CryMP-(Client|Server)64\.exe)$') {
        throw 'Invalid sha256.txt entry'
    }
    $name = $Matches[2]
    if ($hashes.ContainsKey($name)) { throw "Duplicate checksum for $name" }
    $hashes[$name] = $Matches[1].ToUpperInvariant()
}
foreach ($name in 'CryMP-Client64.exe','CryMP-Server64.exe') {
    if (!$hashes.ContainsKey($name)) { throw "Missing checksum for $name" }
    $actual = (Get-FileHash -LiteralPath (Join-Path $Build $name) -Algorithm SHA256).Hash
    if ($actual -ne $hashes[$name]) { throw "Checksum mismatch for $name" }
}
$source = Join-Path $Build 'source.json'
$ci = $null
if (Test-Path -LiteralPath $source) {
    $ci = Get-Content -LiteralPath $source -Raw | ConvertFrom-Json
    if ($ci.sha -notmatch '^[0-9a-f]{40}$' -or $ci.run -notmatch '^\d+$' -or
        $ci.manifest_sha256 -ne (Get-FileHash -LiteralPath $manifest).Hash) {
        throw 'Invalid CI metadata or mismatched sha256.txt'
    }
}
if ($ExpectedSha -and ($ExpectedSha -notmatch '^[0-9a-f]{40}$' -or $ExpectedSha -ne $ci.sha)) {
    throw 'Build does not match the requested full CI revision'
}
[ordered]@{
    server_sha256 = $hashes['CryMP-Server64.exe']
    client_sha256 = $hashes['CryMP-Client64.exe']
    ci = $ci
}
