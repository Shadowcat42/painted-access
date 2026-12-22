# Copies the built mod into the game folder, and the last game log back into logs\.
# The game must be closed (its DLLs are locked while it runs).
# Usage: tools\deploy.ps1 [-Config Release|Debug] [-LogOnly]
param([ValidateSet('Release', 'Debug')][string]$Config = 'Release', [switch]$LogOnly)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$gameBin = Join-Path (& (Join-Path $PSScriptRoot 'game-dir.ps1')) 'Sandfall\Binaries\Win64'
$mod = Join-Path $gameBin 'paintedaccess'  # everything of the mod's but version.dll
$logs = Join-Path $root 'logs'
New-Item -ItemType Directory -Force $logs | Out-Null

# Keep the previous run's log in the repo before a new run overwrites it.
$gameLog = Join-Path $mod 'paintedaccess.log'
if (Test-Path $gameLog) {
    Copy-Item $gameLog (Join-Path $logs 'paintedaccess.log') -Force
    Write-Output "Copied last game log to $logs\paintedaccess.log"
}
if ($LogOnly) { return }

$build = Join-Path $root "build\$Config"
$sounds = Join-Path $mod 'sounds'
New-Item -ItemType Directory -Force $sounds | Out-Null
Copy-Item (Join-Path $build 'version.dll') $gameBin -Force
# The symbols, so a fault's log line names the function and source line.
$pdb = Join-Path $build 'version.pdb'
if (Test-Path $pdb) { Copy-Item $pdb $mod -Force }
Copy-Item (Join-Path $root 'third_party\prism\prism.dll') $mod -Force

# The sounds, as the installer does it: one that's no longer as it came is the player's, and stays.
& (Join-Path $PSScriptRoot 'sound-list.ps1') -Build $build
$list = Join-Path $mod 'sounds.txt'
$shipped = if (Test-Path $list) { @(Get-Content $list) } else { @() }
foreach ($f in Get-ChildItem (Join-Path $build 'sounds') -File) {
    $there = Join-Path $sounds $f.Name
    if ($f.Extension -eq '.wav' -and (Test-Path $there)) {
        $line = '{0}  {1}' -f (Get-FileHash $there -Algorithm SHA256).Hash.ToLowerInvariant(), $f.Name
        if ($shipped -notcontains $line) { Write-Output "Kept your $($f.Name)"; continue }
    }
    Copy-Item $f.FullName $there -Force
}
Copy-Item (Join-Path $build 'sounds.txt') $list -Force
Write-Output "Deployed version.dll, version.pdb, prism.dll and the sounds to $gameBin"
