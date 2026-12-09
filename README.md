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

To uninstall, delete `version.dll`, `prism.dll` and the `paintedaccess*` files from that folder.

## Log

Everything the mod speaks is written to `paintedaccess.log` next to the DLL, in
`Sandfall\Binaries\Win64\`. If something sounds wrong, that file is what to send.

## Supported game builds

The mod checks the game exe on startup. On a build it doesn't know, it says so once and stays off.
See `src/loader/game_versions.h`.
