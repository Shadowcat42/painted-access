# Writes sounds.txt beside a build's sounds folder: the SHA-256 and name of each sound, sha256sum
# style. It's installed as paintedaccess\sounds.txt, so that the next install knows which of the
# sounds in the game folder are still as they came (replaced) and which the player changed (kept).
# Usage: tools\sound-list.ps1 -Build build\Release
param([Parameter(Mandatory)][string]$Build)
$ErrorActionPreference = 'Stop'
$files = @(Get-ChildItem (Join-Path $Build 'sounds') -Filter *.wav | Sort-Object Name)
if (-not $files) { throw "No sounds in $Build. Run tools\build.ps1 first." }
$lines = $files | ForEach-Object { '{0}  {1}' -f (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant(), $_.Name }
[IO.File]::WriteAllText((Join-Path $Build 'sounds.txt'), ($lines -join "`r`n") + "`r`n", [Text.UTF8Encoding]::new($false))
