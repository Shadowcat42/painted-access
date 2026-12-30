# Run once per session with the game at its title screen. The helper follows that game process.
$ErrorActionPreference = 'Stop'
try {
    $player = Join-Path $PSScriptRoot 'bin\e33_ad_player.exe'
    if ((Get-FileHash -LiteralPath $player -Algorithm SHA256).Hash -ne 'E39C436D2413764CF6F79A4212201A483C53866D056F9F10F42C4C6FFCE7A277') {
        throw 'Unexpected player. Check your audio pack before starting it.'
    }
    $game = @(Get-Process -Name SandFall-Win64-Shipping -ErrorAction SilentlyContinue)
    if ($game.Count -ne 1) { throw 'Open Expedition 33, wait for the title menu and try again.' }
    if (Get-Process -Name e33_ad_player -ErrorAction SilentlyContinue) {
        throw 'The audio player is already running. Do not start a second copy.'
    }
    Start-Process -FilePath $player -ArgumentList '--game-pid', $game[0].Id -WorkingDirectory $PSScriptRoot -WindowStyle Hidden
    Write-Output 'Audio description player started. Return to the game.'
} catch {
    Write-Output $_.Exception.Message
    exit 1
}
