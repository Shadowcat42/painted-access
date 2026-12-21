# Painted Access: For Those Who Come After

Painted Access for short.

A screen reader accessibility mod for **Clair Obscur: Expedition 33**, aimed at blind players.

Status: early development. Nothing playable yet.

## Goal of the first milestone

Menus speak through your screen reader (NVDA, JAWS, and others, via the Prism speech library):
the title screen, main menu, settings and the in-game pause menu. Whenever focus moves, you hear
the item's name, its value (on or off, slider percentage, selected option) and its position, such
as "2 of 7". It should work with keyboard and controller.

## How it loads

The mod is a single DLL named `version.dll`, placed next to the game exe in
`Sandfall\Binaries\Win64\`. Windows loads it with the game, and it passes every real
`version.dll` call through to the system copy. It does not need UE4SS, and it does not
conflict with UE4SS mods.

## Installing

Download `PaintedAccess-Setup-<version>.exe` from the
[releases page](https://github.com/Shadowcat42/painted-access/releases) and run it. Windows may say
"Windows protected your PC", because the installer isn't signed: choose More info, then Run anyway.
It asks for administrator rights, as Steam's games folder usually needs them.

The installer is one window. The game folder is filled in when Steam knows where the game is;
otherwise type it, or choose Browse. It's the folder that holds the `Sandfall` folder, for example
`C:\Program Files (x86)\Steam\steamapps\common\Expedition 33`. Then choose Install.

To install by hand instead, unzip `PaintedAccess-<version>.zip` into
`Sandfall\Binaries\Win64\` in the game folder.

## Updating

When the game starts, Painted Access asks GitHub whether a newer version is out. If one is, a
window opens before the game does, with what's changed in a text box you can read line by line,
and three buttons: Update and restart, Skip this version, and Not now. Update downloads the new
installer, checks it against the release's checksums, closes the game, installs the update
(Windows asks for administrator rights), and starts the game again.

The check sends an ordinary request for the list of releases, and nothing about you or your game.
To turn it off, set `check = false` under `[updates]` in `paintedaccess.ini`, or use the Updates
category of the mod's settings menu. Check for updates now, in the same category, looks while you
play; if there's a newer version, the window opens the next time you start the game, even if you
skipped that version or turned the check off.

The check at the start holds the game for at most about 5 seconds (30 after Check for updates now).

## Uninstalling

Run the installer again and choose Uninstall. It asks whether to delete your settings, marks and
log too. By hand: delete `version.dll`, `version.pdb`, `prism.dll`, the `paintedaccess` folder
and the `paintedaccess*` files from `Sandfall\Binaries\Win64\`. A `version.dll` that isn't
Painted Access (another mod's) is never replaced without asking, nor removed.

## Log

Everything the mod speaks is written to `paintedaccess.log` next to the DLL, in
`Sandfall\Binaries\Win64\`. If something sounds wrong, that file is what to send.

## Supported game builds

The mod checks the game exe on startup. On a build it doesn't know, it says so once and stays off.
See `src/loader/game_versions.h`.

## License

Painted Access is free software under the [GNU General Public License, version 3](LICENSE), with
[an additional permission](LICENSE-EXCEPTION.md) to combine it with the game. You may use, change
and share it; if you share your own version, share its source under the same license too.

The source is at https://github.com/Shadowcat42/painted-access. Bundled libraries keep their own
licenses: [Prism](https://github.com/ethindp/prism) (MPL-2.0) and
[MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause). Painted Access is a fan project,
not made or endorsed by the game's developer or publisher.
