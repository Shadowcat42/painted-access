# Packages a built release into out\: the installer, a zip for installing by hand, and
# SHA256SUMS.txt (the in-game updater checks the installer against it).
# Run tools\build.ps1 -Version <same version> first.
# Usage: tools\package.ps1 -Version 1.2.3 [-Config Release]
param([Parameter(Mandatory)][string]$Version, [ValidateSet('Release', 'Debug')][string]$Config = 'Release')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root "build\$Config"
$out = Join-Path $root 'out'

$dll = Join-Path $build 'version.dll'
if (-not (Test-Path $dll)) { throw "No $dll. Run tools\build.ps1 -Version $Version first." }
$built = (Get-Item $dll).VersionInfo.ProductVersion
if ($built -ne $Version) { throw "version.dll is $built, not $Version. Run tools\build.ps1 -Version $Version." }

if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory $out | Out-Null

& (Join-Path $PSScriptRoot 'sound-list.ps1') -Build $build

# The installer.
$iscc = (Get-Command iscc.exe -ErrorAction SilentlyContinue).Source
if (-not $iscc) {
    foreach ($dir in "${env:ProgramFiles(x86)}\Inno Setup 6", "$env:ProgramFiles\Inno Setup 6", "$env:LOCALAPPDATA\Programs\Inno Setup 6") {
        if (Test-Path "$dir\ISCC.exe") { $iscc = "$dir\ISCC.exe"; break }
    }
}
if (-not $iscc) { throw 'Inno Setup 6 (ISCC.exe) not found. Install it from jrsoftware.org, or: choco install innosetup' }
& $iscc /Qp "/DMyVersion=$Version" "/DBuildDir=$build" "/DOutputDir=$out" (Join-Path $root 'installer\paintedaccess.iss')
if ($LASTEXITCODE) { throw 'The installer failed to build.' }

# The zip: version.dll and the mod's folder go straight into Sandfall\Binaries\Win64.
$stage = Join-Path $out 'zip'
$docs = Join-Path $stage 'paintedaccess'
New-Item -ItemType Directory "$docs\licenses\prism", "$docs\licenses\minhook" -Force | Out-Null
Copy-Item $dll $stage
Copy-Item (Join-Path $build 'version.pdb'), (Join-Path $root 'third_party\prism\prism.dll') $docs
Copy-Item (Join-Path $root 'README.md'), (Join-Path $root 'CHANGES.md') $docs
Copy-Item (Join-Path $root 'LICENSE'), (Join-Path $root 'LICENSE-EXCEPTION.md') "$docs\licenses"
Copy-Item (Join-Path $root 'third_party\prism\NOTICE') "$docs\licenses\prism"
Copy-Item (Join-Path $root 'third_party\prism\LICENSES\*') "$docs\licenses\prism" -Recurse
Copy-Item (Join-Path $root 'third_party\minhook\LICENSE.txt') "$docs\licenses\minhook"
Copy-Item (Join-Path $build 'sounds') $docs -Recurse
Copy-Item (Join-Path $build 'sounds.txt') $docs
$zip = Join-Path $out "PaintedAccess-$Version.zip"
Compress-Archive -Path "$stage\*" -DestinationPath $zip
Remove-Item $stage -Recurse -Force

# Checksums, sha256sum style.
$sums = Get-ChildItem $out -File | Sort-Object Name | ForEach-Object {
    '{0}  {1}' -f (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant(), $_.Name
}
[IO.File]::WriteAllText((Join-Path $out 'SHA256SUMS.txt'), ($sums -join "`n") + "`n", [Text.UTF8Encoding]::new($false))
Get-ChildItem $out | ForEach-Object { Write-Output "out\$($_.Name)" }
