# Builds the mod and runs the core unit tests.
# Usage: tools\build.ps1 [-Config Release|Debug] [-Version 1.2.3]
# Without -Version the build is a dev build (0.0.0-dev), which never updates itself.
param([ValidateSet('Release', 'Debug')][string]$Config = 'Release', [string]$Version = '0.0.0-dev')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

# Enter the MSVC developer environment if cl.exe isn't already on PATH.
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { throw 'Visual Studio 2022 Build Tools not found. See AGENTS.md, Build.' }
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'No Visual Studio install with the C++ x64 tools was found.' }
    Import-Module (Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll')
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
}

$build = Join-Path $root "build\$Config"
cmake -S $root -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$Config" "-DPA_VERSION=$Version"
if ($LASTEXITCODE) { throw 'CMake configure failed.' }
cmake --build $build
if ($LASTEXITCODE) { throw 'Build failed.' }
& (Join-Path $build 'e33core_tests.exe')
if ($LASTEXITCODE) { throw 'Unit tests failed.' }
Write-Output "Built $build\version.dll; unit tests passed."
