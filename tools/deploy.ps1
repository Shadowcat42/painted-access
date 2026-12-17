# Copies the built mod into the game folder, and the last game log back into logs\.
# The game must be closed (its DLLs are locked while it runs).
# Usage: tools\deploy.ps1 [-Config Release|Debug] [-LogOnly]
param([ValidateSet('Release', 'Debug')][string]$Config = 'Release', [switch]$LogOnly)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$gameBin = Join-Path (& (Join-Path $PSScriptRoot 'game-dir.ps1')) 'Sandfall\Binaries\Win64'
$logs = Join-Path $root 'logs'
New-Item -ItemType Directory -Force $logs | Out-Null

# Keep the previous run's log in the repo before a new run overwrites it.
$gameLog = Join-Path $gameBin 'paintedaccess.log'
if (Test-Path $gameLog) {
    Copy-Item $gameLog (Join-Path $logs 'paintedaccess.log') -Force
    Write-Output "Copied last game log to $logs\paintedaccess.log"
}
if ($LogOnly) { return }

$build = Join-Path $root "build\$Config"
Copy-Item (Join-Path $build 'version.dll') $gameBin -Force
# The symbols, so a fault's log line names the function and source line.
$pdb = Join-Path $build 'version.pdb'
if (Test-Path $pdb) { Copy-Item $pdb $gameBin -Force }
Copy-Item (Join-Path $root 'third_party\prism\prism.dll') $gameBin -Force
Write-Output "Deployed version.dll, version.pdb and prism.dll to $gameBin"
