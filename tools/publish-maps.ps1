# The ready-made maps players download: gathers them, checks each as the mod reads it, and lists them in maps.txt. With -Publish it
# also uploads the ones that changed to the GitHub release "maps" (never without the user's word, docs/releasing.md).
# Usage: tools\publish-maps.ps1 [-Publish]      (build first: it uses build\dev\maps_tool.exe)
param([switch]$Publish)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$repo = 'Shadowcat42/painted-access'
$tool = @('dev', 'Release') | ForEach-Object { Join-Path $root "build\$_\maps_tool.exe" } | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $tool) { throw 'No maps_tool.exe. Build the mod first.' }

$out = Join-Path $root 'out-maps'
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory $out | Out-Null
$maps = @(Get-ChildItem (Join-Path $root 'assets\levels\*\exact\*.map'))
$twice = $maps | Group-Object Name | Where-Object Count -gt 1
if ($twice) { throw "More than one of: $($twice.Name -join ', ')" }
$maps | Copy-Item -Destination $out
& $tool list $out
if ($LASTEXITCODE) { throw 'Nothing published: see the maps named above.' }
$list = Join-Path $out 'maps.txt'

# What's published now.
$old = @()
$there = $false
$assets = @()
$tags = gh release list --repo $repo --limit 100 --json tagName | ConvertFrom-Json
if ($LASTEXITCODE) { throw 'Could not ask GitHub for the releases. Signed in (gh auth status)?' }
if (@($tags | ForEach-Object { $_.tagName }) -contains 'maps') {
    $there = $true
    $assets = @((gh release view maps --repo $repo --json assets | ConvertFrom-Json).assets | ForEach-Object { $_.name })
    if ($assets -contains 'maps.txt') {
        $tmp = Join-Path $out 'published'
        gh release download maps --repo $repo --pattern maps.txt --dir $tmp
        if ($LASTEXITCODE) { throw 'Could not read the published list.' }
        $old = @(Get-Content (Join-Path $tmp 'maps.txt'))
        Remove-Item $tmp -Recurse -Force
    }
}
$new = @(Get-Content $list)
$changed = @($new | Where-Object { $old -notcontains $_ } | ForEach-Object { ($_ -split '\s+')[3] })
# One that never arrived is sent again too.
$changed = @($changed + ($new | ForEach-Object { ($_ -split '\s+')[3] } | Where-Object { $assets -notcontains $_ }) | Sort-Object -Unique)
$gone = @($assets | Where-Object { $_ -like '*.map' -and -not (Test-Path (Join-Path $out $_)) })
$size = ($changed | ForEach-Object { (Get-Item (Join-Path $out $_)).Length } | Measure-Object -Sum).Sum
Write-Output ("{0} to upload, {1:N0} MB; {2} to withdraw" -f $changed.Count, ($size / 1e6), $gone.Count)
$changed | ForEach-Object { Write-Output "  $_" }
$gone | ForEach-Object { Write-Output "  withdraw $_" }
if (-not $Publish) { Write-Output 'Nothing was published. -Publish does that.'; return }

if (-not $there) {
    # Not "latest": that's the mod's own release.
    gh release create maps --repo $repo --latest=false --title 'Ready-made maps' --notes 'Maps of the levels, which Painted Access downloads itself if you say so. There is nothing to install here.'
    if ($LASTEXITCODE) { throw 'Could not make the release.' }
}
# The maps first and the list after them. Someone fetching in between gets a sum that doesn't match and tries again at the next start.
foreach ($f in $changed) {
    gh release upload maps (Join-Path $out $f) --repo $repo --clobber
    if ($LASTEXITCODE) { throw "Could not upload $f. The list still names the ones before; run this again." }
}
gh release upload maps $list --repo $repo --clobber
if ($LASTEXITCODE) { throw 'The maps are up but the list is not. Run this again.' }
foreach ($f in $gone) { gh release delete-asset maps $f --repo $repo --yes }
Write-Output 'Published.'
