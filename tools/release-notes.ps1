# Writes one version's section of CHANGES.md (the lines under "## <version>", without the heading)
# to a file, for the GitHub release body. Fails if CHANGES.md has no section for that version.
# Usage: tools\release-notes.ps1 -Version 1.2.3 [-Out release-notes.md] [-Changes CHANGES.md]
param([Parameter(Mandatory)][string]$Version, [string]$Out = 'release-notes.md', [string]$Changes)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $Changes) { $Changes = Join-Path $root 'CHANGES.md' }
$lines = @(Get-Content $Changes -Encoding utf8)
$start = -1
for ($i = 0; $i -lt $lines.Count; $i++) {
    # "## 1.2.3" or "## 1.2.3 (2027-01-15)"
    if ($lines[$i] -match "^##\s+v?$([regex]::Escape($Version))(\s|$)") { $start = $i + 1; break }
}
if ($start -lt 0) { throw "CHANGES.md has no '## $Version' section. Rename '## Unreleased' to it before tagging (docs/releasing.md)." }
$end = $lines.Count
for ($i = $start; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -match '^##\s') { $end = $i; break }
}
$body = ($lines[$start..($end - 1)] -join "`n").Trim()
if (-not $body) { throw "The '## $Version' section of CHANGES.md is empty." }
[IO.File]::WriteAllText((Join-Path (Get-Location) $Out), $body + "`n", [Text.UTF8Encoding]::new($false))
Write-Output "Wrote the notes for $Version to $Out"
