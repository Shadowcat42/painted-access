# AGENTS.md: rules for anyone (human or agent) working on Painted Access

## Project shape

- **Target:** Clair Obscur: Expedition 33, UE 5.4, Win64 shipping exe
  `Sandfall\Binaries\Win64\SandFall-Win64-Shipping.exe`.
- **Loading:** the mod is a standalone DLL that loads as a `version.dll` proxy. It is **not** a
  UE4SS mod. Building UE4SS C++ mods needs the private UEPseudo repo, and other E33 mods pin
  their own UE4SS versions, so we stay out of that. A UE4SS backend may come later, which is
  why all Unreal access lives in `src/engine/`.
- **Game types:** the engine layer reads properties by name through Unreal's own reflection data
  at run time, so it never compiles the SDK. Per build it needs only three addresses (GObjects,
  FName::AppendString, ProcessEvent), stored in `core/game_versions.h`. The Dumper-7 SDK for each
  build, under `sdk/<build>/` (gitignored), is the reference for those addresses and for class and
  property names. We use the prebuilt UE4SS only as a tool for exploring the game.

## Layers (dependencies point downward only)

| Folder | May touch | Purpose |
|---|---|---|
| `src/loader/` | everything | DLL entry, `version.dll` forwarding, version gate, startup order |
| `src/ui/` | engine, input, core, speech | readers: `ui.cpp` dispatch and mod commands, `widgets` helpers, `focus` (menus, dialogs), `screens` (text that appears by itself), `battle`, `nav` (world scanner, guided walking, auto-walk) |
| `src/input/` | Win32, MinHook, core, speech | the mod's own input: XInputGetState hook (mod button and chords, hidden from the game), keyboard polling; commands queued for the game thread |
| `src/engine/` | Win32, MinHook | **the only code that knows Unreal's memory layout** |
| `src/speech/` | Win32, Prism | `speech::speak(utf8, interrupt)` |
| `src/core/` | the standard library only | pure logic, unit-tested in `tests/` |
| `src/log.*` | the standard library only | the log file; usable from every layer |

`src/core` must not include Windows or engine headers. Anything that can be decided without
the game belongs there and gets a doctest.

## Speech rules

- **Parity with sighted players.** Speak only what the game shows on screen (or plays as sound).
  Hidden engine data stays hidden: internal flags, invisible actors and trigger zones, numbers the
  HUD doesn't display. Directions to things a sighted player can see are fine; they stand in for eyesight.
  Kept exception until the nav overhaul: the scanner lists trigger zones and hidden actors, because
  some triggers start dialogue a sighted player walks through naturally and a guided player could miss.
- Game text is spoken verbatim, apart from removing rich-text markup.
- All wording the mod writes itself lives in `src/core/strings.h`. Never inline an English
  string anywhere else.
- Speech interrupts only on focus moves and on direct feedback to a key the player pressed.
  Everything else queues.
- Every spoken line is logged: `[speak]` for queued lines, `[speak!]` for interrupting ones.
- Never say the same line twice for a single focus move (see `core/announce_gate`).

## Engine rules

- Never keep a `UObject*` across frames. Store the object's index and serial number, and
  resolve them again each tick.
- Engine calls happen only on the game thread, inside the tick or ProcessEvent hook. Speech
  can be called from any thread.
- Install hooks only after the version gate has passed.
- FText is turned into a string by calling `KismetTextLibrary.Conv_TextToString` through
  ProcessEvent, not by reading FText internals, which change between engine versions.
- Every hook body is wrapped in an SEH guard (the build uses `/EHa` so faults unwind destructors). If it throws, it logs once and disables that
  feature instead of crashing the game.

## Files and paths

- Logs and settings live **next to the DLL** in the game folder, never in AppData.
  `tools/deploy.ps1` also copies the last log into `logs/`, which is gitignored.

## Build

- MSVC (VS 2022 17.13+), CMake and Ninja, with the static CRT (`/MT`).
- `tools/build.ps1` builds everything and runs the unit tests.
  `tools/deploy.ps1` copies the DLL and `prism.dll` into the game folder.

## Evidence

- Don't assume. Check what can be checked: the log, the code, the game's data, earlier logs.
  When something can't be checked, say so, and call a guess a guess, with what would confirm it.
- Before changing behaviour that once worked, compare against the logs from when it worked.

## Testing in game

- Do not launch or drive the game unless the user has said the computer is free. By default,
  ask them to run it and then read `paintedaccess.log`.

## Traps and lessons

(Add entries as we learn them: what broke, why, and how to recognise it.)

- **The exe's PE TimeDateStamp isn't a date.** It's a reproducible-build hash (0xC2CCDB0B decodes
  to the year 2073). It still changes with every build, so the version gate keys on it together
  with SizeOfImage.
- **UE4SS's "fatal error" dialog doesn't mean UE4SS crashed.** Its crash handler catches any crash
  in the process and writes `ue4ss\crash_*.dmp`. Read the dump: the faulting module has been
  UE4SS's Lua VM (our exploration script's threading) and Dumper-7 (dumping too early).
- **Never use UE4SS Lua `LoopAsync` + `ExecuteInGameThread`.** It corrupted the Lua state and
  crashed the game. Use `LoopInGameThreadWithDelay`.
- **Dumper-7 must not run while the main menu is still loading.** The loader waits 60 s after the
  game window appears before loading it.
- **The game's menus use Slate/CommonUI focus,** so focus tracking can follow the game
  (see docs/ui-map.md).
- **The game imports `UIAutomationCore.dll`,** which means Unreal's Slate accessibility (UIA) is
  probably compiled in. Worth testing whether turning it on gets NVDA reading anything natively,
  before writing custom readers for every screen.
- **The navmesh only covers patches of the player's walkable area** (it's built for AI). In
  Lumière's opening it gave 0-point or 4 m stub routes toward a target 70 m away, and following
  the stub stranded the player where pointing straight had worked. The guide follows a route only
  when it ends within 3 m of the target. Real routing for the player will need something else
  (traces against collision, or the game's own traversal points).
- **A battle manager can outlive its battle.** After the Sophie duel, the old
  AC_jRPG_BattleManager_C object still resolved, with an empty enemy list, and the mime fight
  that followed was never read: the mod only searched when it had no manager. It now searches on
  every battle HUD activation and takes the manager that has enemies.
- **Never walk the object array in play.** find_object(s)_of_class and for_each_object visit
  every UObject (20-30 ms, a dropped frame, and lost parries). Reach objects by path from the
  world/player, or take them from the ProcessEvent hook (watch_function: e.g. the battle manager
  announces itself). The one allowed scan: bindings, once per session. The scanner still walks it
  on demand (known, to fix in the nav overhaul).
- **UE4SS is disabled** (2026-12-08): its loader is `Sandfall\Binaries\Win64\dwmapi.dll.ue4ss-off`.
  It had been left running since the exploration phase, with the E33Explore Lua script calling
  FindAllOf("Widget") plus two UFunction calls per widget every 250 ms on the game thread. That
  stalled every input, game and mod alike, and survived turning our mod off. Rename it back to
  `dwmapi.dll` only for a deliberate exploration session, and disable it again afterwards.
