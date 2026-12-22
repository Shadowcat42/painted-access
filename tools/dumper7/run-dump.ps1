# Installs (or with -Cleanup removes) Dumper-7 in the mod's folder so the next game launch dumps the SDK.
param([string]$DumperDll, [switch]$Cleanup)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$game = & (Join-Path (Split-Path -Parent $PSScriptRoot) 'game-dir.ps1')
$bin = Join-Path $game 'Sandfall\Binaries\Win64'
# Dumper-7 reads Dumper-7.ini from the process's current folder; cover both likely ones.
$iniTargets = @($bin, $game)

if ($Cleanup) {
    Remove-Item (Join-Path $bin 'paintedaccess\Dumper-7.dll') -ErrorAction SilentlyContinue
    foreach ($t in $iniTargets) { Remove-Item (Join-Path $t 'Dumper-7.ini') -ErrorAction SilentlyContinue }
    Write-Output 'Dumper-7 removed from the game folder.'
    return
}
if (-not $DumperDll -or -not (Test-Path $DumperDll)) { throw 'Pass -DumperDll <path to Dumper-7.dll>.' }
New-Item -ItemType Directory -Force (Join-Path $root 'sdk'), (Join-Path $root 'logs') | Out-Null
Copy-Item $DumperDll (Join-Path $bin 'paintedaccess\Dumper-7.dll') -Force
foreach ($t in $iniTargets) { Copy-Item (Join-Path $PSScriptRoot 'Dumper-7.ini') $t -Force }
Write-Output "Dumper-7 installed. Launch the game and wait at the main menu."
