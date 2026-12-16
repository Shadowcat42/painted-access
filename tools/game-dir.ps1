# Prints the game's install folder: the Steam library that holds app 1903340.
# Set E33_GAME_DIR to use another install.
$ErrorActionPreference = 'Stop'
if ($env:E33_GAME_DIR) { return $env:E33_GAME_DIR }
$steam = (Get-ItemProperty 'HKCU:\Software\Valve\Steam' -ErrorAction SilentlyContinue).SteamPath
if (-not $steam) { throw 'Steam not found. Set E33_GAME_DIR to the game folder.' }
$libraries = @($steam) + (Select-String -Path (Join-Path $steam 'steamapps\libraryfolders.vdf') -Pattern '"path"\s+"([^"]+)"' |
    ForEach-Object { $_.Matches[0].Groups[1].Value -replace '\\\\', '\' })
foreach ($lib in $libraries) {
    $manifest = Join-Path $lib 'steamapps\appmanifest_1903340.acf'
    if (Test-Path $manifest) {
        $dir = (Select-String -Path $manifest -Pattern '"installdir"\s+"([^"]+)"').Matches[0].Groups[1].Value
        return (Join-Path $lib "steamapps\common\$dir")
    }
}
throw 'Clair Obscur: Expedition 33 is not installed in any Steam library. Set E33_GAME_DIR.'
