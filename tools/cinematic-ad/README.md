# Cinematic audio description for Expedition 33

This optional companion plays recorded English descriptions of the action in cutscenes.
It does not read menus or give directions. Painted Access still handles those.
You can leave both the dialogue and subtitle readers on. If the screen reader repeats lines
you can already hear, turn off Read subtitles in Painted Access. That also affects battles.

## What you need

- The Windows game, closed while you install. Keep your normal Painted Access installation.
- UE4SS with Lua support. The original companion was developed with UE4SS 4 experimental,
  revision 35126df9. Painted Access itself does not need UE4SS. The two loaders must use
  different names. UE4SS uses dwmapi.dll in the reference installation. Leave the
  version.dll that belongs to Painted Access alone.
- The separate narration pack from the contributor. It supplies the audio folder and
  bin/e33_ad_player.exe. No game files, UE4SS or Painted Access binaries come with it.
  The player is a separate Windows program. The review branch contains the timing,
  descriptions and Lua code, not the player or the recordings.

This is a proposed companion. Running both mods together still needs an in-game test.
Do not install a second copy if E33_CinematicAD is already present. Nothing here needs
the other screen reader mod. Running two full screen reader mods can repeat announcements.

## Installing the complete zip

1. Open the game folder, then Sandfall, Binaries, Win64, ue4ss, Mods.
2. Extract the E33_CinematicAD folder from the companion zip into Mods.
   Check that E33_CinematicAD contains Scripts, audio, bin and enabled.txt directly.
   The empty enabled.txt enables this Lua mod. If your UE4SS uses a mods.txt list,
   make sure it has a single entry for E33_CinematicAD with the value 1.
3. Start the game. At the title menu, open E33_CinematicAD and run Start descriptions.cmd
   once. It checks the player file and starts it for the running game. Press a key to
   close its message, then switch back to the game. Repeat this step on each launch.
   The Lua script cannot start programs. Without the player, it skips description pauses.
4. Play a cutscene. Descriptions follow the scene, so loading a later save won't
   read earlier scenes. To try the opening, use a spare slot rather than overwriting a save.

## Controls

Hold Control and Shift together, then press one of these keys.

- F9 toggles description.
- F7 toggles extended description. Two short recordings announce the change.
- F10 lowers the voice volume. F11 raises it.
- F12 toggles a diagnostic log in the companion folder. It is off by default.
  The log and the manifest contain spoilers.

Extended description is on by default. Where speech would overlap, the companion can
pause the scene for the description, then resume. Certain camera scenes use an experimental
slowdown instead. Set extended_inworld to false in Scripts/config.lua to turn just that off.
With extended mode off, the scene keeps playing and voices can overlap. The player's
volume and ducking controls are independent of Painted Access speech. The hotkeys change
the current session. Edit Scripts/config.lua for defaults.

To remove it, close the game, move E33_CinematicAD out of Mods and remove its line
from mods.txt if you added one. Leave the other mods in place.

## For the maintainer

This is an optional Lua companion, outside the DLL and release installer. It uses the
game's sequence players, camera switches and dialogue events to select cues. It sends
playback requests over a local named pipe. It never needs a saved game, log or account
to build a pack. Do not run two audio players against the same pipe.

The manifest includes story spoilers. There are 79 entries and 2,000 timed cues using
1,996 distinct narration recordings. No cutscene video or game soundtrack is required.
The original player and voice assets are distributed separately. The helper is supplied
as a Windows binary in the private test pack. Its source and redistribution terms need
review before any release. Check the player's provenance before running it. The hash in
the startup script pins the tested file, not its publisher.

With Lua 5.4, run lua test.lua from this directory. The tests use a mock player and
sequence and work without the pack, game or UE4SS. With Python 3 and a trusted local
copy of the original E33_CinematicAD folder, run python pack.py SOURCE OUTPUT.zip.
Only the three reviewed scripts, the launcher, the enable marker, this guide, the
matching player and the referenced recordings go in the zip. The packer never
installs, launches or downloads anything.

For a live check, first verify that Painted Access speaks at the title, then try a
short scene, pausing and skipping it. Check that speech resumes, the game volume
returns and the next scene never reads a late line from the previous one. Check a
pre-rendered scene and an in-world camera change separately.
