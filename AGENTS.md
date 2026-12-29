# AGENTS.md: rules for anyone (human or agent) working on Painted Access

"The user" or "the player" here and in `docs/` is the project's owner.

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
| `src/ui/` | engine, input, core, speech, update (the menu's manual check) | readers: `ui.cpp` dispatch and mod commands, `widgets` helpers, `focus` (menus, dialogs), `screens` (text that appears by itself), `battle`, `nav` (world scanner, nav commands), `nav_route` (the mod's own map and routes, guided walking, auto-walk with traversal moves, ledge guard; see docs/navigation.md), `explore` (explore mode's wall hum and pings) |
| `src/input/` | Win32, MinHook, core, speech | the mod's own input: hooks on XInputGetState and on Sony's pad library in the exe (mod button and chords, hidden from the game), keyboard polling; commands queued for the game thread |
| `src/engine/` | Win32, MinHook | **the only code that knows Unreal's memory layout** |
| `src/update/` | Win32, WinHTTP, MinHook, core | the updater: checks GitHub releases before the game window opens, shows the changelog dialog, starts the installer (docs/releasing.md) |
| `src/audio/` | Win32, XAudio2 | navigation cue sounds: files from `sounds/` in the mod's folder, or the same tones generated (`tones.cpp`; a new cue also needs a line in `installer/sounds-readme.txt`), pan and pitch |
| `src/speech/` | Win32, Prism | `speech::speak(utf8, kind)`: Answer, Event or Urgent |
| `src/core/` | the standard library only | pure logic, unit-tested in `tests/` |
| `src/log.*` | the standard library only | the log file; usable from every layer |

`src/core` must not include Windows or engine headers. Anything that can be decided without
the game belongs there and gets a doctest.

## Speech rules

- **Parity with sighted players.** Speak only what the game shows on screen (or plays as sound).
  Hidden engine data stays hidden: internal flags, invisible actors and trigger zones, numbers the
  HUD doesn't display. Directions to things a sighted player can see are fine; they stand in for eyesight.
  Kept exception for now (the user's call): the scanner lists trigger zones (their own category), because
  some triggers start dialogue a sighted player walks through naturally and a guided player could miss.
  The objective command is the intended replacement: like TLOU Part II's navigation assistance, it
  points only at the nearest live story point, standing in for what level design shows a sighted player.
- Game text is spoken verbatim, apart from removing rich-text markup.
- All wording the mod writes itself lives in `src/core/strings.h`. Never inline an English
  string anywhere else. The one exception is the table of weapon descriptions, `src/core/weapon_looks.cpp`,
  written from the game's pictures: look at the picture again before changing what one says is there.
- **Every spoken line names its kind** (`speech::Kind`, no default; the user's design, 2026-12-16,
  as in the reference mods). Interrupting follows from the kind, never from timing alone:
  - `Answer`: the reply to the player's input (focus moves, values, battle selections and targets,
    mod commands, QTE results). Interrupts if anything was pressed or held in the last second, so
    a result the game shows a few frames late still interrupts; otherwise queues (focus the game
    moves by itself).
  - `Event`: what happens by itself (turns, hits, dialogue, notifications, route guidance), and any
    line that follows another in the same response (the first target after the chosen skill, text
    a screen shows under its title). Always queues.
  - `Urgent`: must be heard now (a confirmation dialog, a conversation line replacing the one on
    screen, a fault, the speech reset). Always interrupts.
  A response with two lines: the first is an `Answer`, the rest `Event`, or the second would cut
  off the first. Watch pages that move focus by themselves as they open (the skill tree: focus.cpp
  holds those lines, and focus within 1.5 s of a screen's title queues, unless the player
  pressed something since the title).
- Every spoken line is logged: `[speak]` for queued lines, `[speak!]` for interrupting ones.
- Never say the same line twice for a single focus move (see `core/announce_gate`).
- **Say only what's new and useful.** No filler or role words the content already makes clear
  (a dialog's question and its Confirm/Cancel prompts need no "dialog"), and no re-reading what
  was just said (focus returning to the item that was focused when a dialog opened is silent).
  Before adding a word, label or re-announcement, ask whether the player learns anything from it;
  if unsure, leave it out. The user can ask for more.
- **Anything shown at once that's more than a line is also reviewable from a buffer** (the user's
  rule, 2026-12-15). It's still read as it appears or as focus lands on it (full descriptions
  included); the buffer is for going back over it a line at a time with the review commands
  (next/previous fighter: buffer; next/previous line: line).
- **A new screen's reader covers everything the screen shows** (the user's rule, 2026-12-19, after
  the flag menu turned out to read only its buttons). Before writing it, list what the game puts
  there from its widget tree and scripts (`tools/assetdump`), nested widgets, icons, numbers drawn
  by a material and notification stars included, and account for each: said on opening, said with
  focus, in a buffer, or left out because it isn't shown. Which one depends on context: what the
  player needs at once is spoken, the rest goes in the buffer. A screen that "works" because its
  buttons take focus still needs this check.
- **Buffers follow the situation, as in Say the Spire** (the model the user chose): there is no
  fixed layout per screen. What's focused or open decides the buffers: its own details first, then
  the page's, then the general ones (the character sheet; in battle the fighters). Moving focus, or
  opening and closing a wheel, starts them over at the first. Don't add buffers that repeat what
  focus already moves through (no "equipped" list on a page whose slots take focus).
  **Keep a buffer's scope narrow** (the user's call, 2026-12-15): one buffer for the focused item,
  holding what belongs to it, rather than one per panel. On the attributes page that's the focused
  attribute and the combat stats the game highlights for it, not every attribute and stat. Battle:
  battle.cpp; victory screen: results.cpp; expedition flag: rest_point.cpp; shop: merchant.cpp; Curator: curator.cpp; menu pages: `review.cpp` (character, skills, skill
  tree, pictos, weapons, attributes so far). Last on every page: the buttons it shows (`prompts.cpp`). Descriptions keep the game's line
  breaks and are split into sentences (`core::description_lines`).

## Engine rules

- Never keep a `UObject*` across frames. Store the object's index and serial number, and
  resolve them again each tick.
- Engine calls happen only on the game thread, inside the tick or ProcessEvent hook. Speech
  can be called from any thread.
- Install hooks only after the version gate has passed.
- FText is turned into a string by calling `KismetTextLibrary.Conv_TextToString` through
  ProcessEvent, not by reading FText internals, which change between engine versions.
- Every hook body is wrapped in an SEH guard (the build uses `/EHa` so faults unwind destructors). If it throws, it logs once and disables that
  feature instead of crashing the game. Each module in ui.cpp's tick (`timed`) has its own guard
  (`engine::guard`): a fault turns off that module only, releases the controller and sounds, and
  says which part stopped. A fault outside any module (an event handler) still stops the whole mod.
- **Read a fault from its log lines.** The `[error] engine:` line gives the access (e.g. "reading
  0x10"), the faulting instruction as module+offset, and for the mod's own code its function and
  source line; `[fault] called from` lines give the stack. Names come from `version.pdb`, which the
  release build writes and deploy copies into the mod's folder: without a matching PDB only module+offset
  is shown (look it up against the PDB of that exact build).

## Files and paths

- The game is the Steam install. `tools/game-dir.ps1` finds it (from Steam's library list, or
  `E33_GAME_DIR` if set); every tool that touches the game asks it. The repo can be anywhere.
- **Only `version.dll` lies among the game's files** (the user's call, 2026-12-22). Everything else,
  what the mod ships and what it writes (settings, log, marks), goes in the `paintedaccess` folder
  beside it, never in AppData. A new file there also needs a line in the installer's Uninstall.
  `tools/deploy.ps1` also copies the last log into `logs/`, which is gitignored.

## Build

- MSVC (VS 2022 17.13+), CMake and Ninja, with the static CRT (`/MT`).
- `tools/build.ps1` builds everything and runs the unit tests. `-Version 1.2.3` sets the version;
  without it the build is `0.0.0-dev`, which never checks for updates.
  `tools/deploy.ps1` copies the DLL, `prism.dll` and the sounds into the game folder.
- Releases come from GitHub Actions when a `v*` tag is pushed: see docs/releasing.md. Never tag a
  version without the user's word.
- Player-facing changes go in `CHANGES.md`. Until the first release, add them at the top of `## Before
  the first release`, and leave `## Unreleased` as it is. After it, add them under `## Unreleased` with
  the change itself: that section becomes the release notes and what the updater shows players.

## Evidence

- Don't assume. Check what can be checked: the log, the code, the game's data, earlier logs.
  When something can't be checked, say so, and call a guess a guess, with what would confirm it.
- Before changing behaviour that once worked, compare against the logs from when it worked.

## Testing in game

- Do not launch or drive the game unless the user has said the computer is free. By default,
  ask them to run it and then read `paintedaccess.log`.

## Traps and lessons

(Add entries as we learn them: what broke, why, and how to recognise it.)

- **An engine trace can fail to return, and no time budget helps then.** A line over a landscape that meets a
  square's corner exactly can loop for good in `FHeightField::GridCast`. It took Gestral Village's 20 cm squares: with
  the 50 cm and larger ones of the levels before it, a replay never stuck (`assetdump landgrid` lists a level's). Every query that moves sideways goes through `off_corners` (engine.cpp); a new one must too.
  How to recognise it (Gestral Village, 2026-12-25): the game stops responding, the log ends without a fault
  except for `foreground` lines, and the game thread's stack stays inside one trace.
- **The game doesn't read every controller through XInput.** A PlayStation pad Windows shows as itself goes through Sony's
  library inside the exe, so a hook on XInput alone never sees it, while the game works fine (a tester's DualSense,
  2026-12-28). See docs/input-bindings.md, "PlayStation controllers read directly"; a new game build needs its two addresses.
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
  the stub stranded the player where pointing straight had worked. So the mod no longer uses it: routes come from its own
  map, built from collision traces and the game's traversal points (docs/navigation.md).
- **A battle manager can outlive its battle.** After the Sophie duel, the old
  AC_jRPG_BattleManager_C object still resolved, with an empty enemy list, and the mime fight
  that followed was never read: the mod only searched when it had no manager. It now searches on
  every battle HUD activation and takes the manager that has enemies.
- **Never key a cache by an object's address alone.** Functions and classes are freed when levels
  and menus unload, and a new one can be made at the same address. A water surface's ReceiveTick
  took a widget's BP_OnActivated address and every frame counted as "a screen opened", stopping
  auto-walk at once (2026-12-10). Keep the name and owner with the entry and check them on each
  hit (`FnEvent`, `by_class` in engine.cpp), or key by name. The same goes for caches keyed by
  name that hold a pointer: `find_class` kept raw class pointers forever, and a level's Blueprint
  classes can unload with it. It now keeps a `Ref` and resolves it on each hit (2026-12-16).
- **Explore runs the link reading in free play.** `traversal_points` re-reads the level's links
  every 10 s and its wall holds every 2 s, while levels stream in and out around the player; before
  explore mode that code ran only when a route started. A fault there (0xC0000005, after the
  handholds line, Spring Meadows 2026-12-16) is why per-module guards and fault locations exist.
  The exact pointer is still unknown: the next fault's stack lines will say.
- **"Can the player move?" is the game's own input lock**, `BP_InputLockComponent.IsMovementInputLocked`
  on the player controller, not the engine's `IsMoveInputIgnored`, which this game never sets. Ask
  `route::held_reason` (docs/navigation.md), which knows the exceptions. A new exploration sound uses
  `route::quiet_reason`; a new command gets its situations in `kCommands` (config.cpp).
- **Never walk the object array in play.** find_object(s)_of_class and for_each_object visit
  every UObject (20-30 ms, a dropped frame, and lost parries). Reach objects by path from the
  world/player, or take them from the ProcessEvent hook (watch_function: e.g. the battle manager
  announces itself). The one allowed scan: bindings, once per session. The scanner lists actors through
  `engine::actors_of_class` (GetAllActorsOfClass); it walks the array only if that call fails,
  and logs a warning when it does. `engine::find_class` also walks the
  array when a class isn't loaded, so a miss is cached for a minute.
- **Array out-parameters (`engine::ArrayBuffer`) are reused, not freed.** The engine allocates the
  TArray's memory with its own allocator, which the mod can't free; `actors_of_class` and
  `actors_with_interface` keep one buffer each, so the engine reuses that allocation.
- **Settings are for player preferences only.** Don't add ini switches for how something works
  internally, or to keep an old system alongside its replacement: replace it.
- **Every setting is in the settings menu** (core/settings_menu.cpp, a pure model with tests;
  ui.cpp applies and saves). A new setting gets a Config field, a line in `config_text` (the ini
  is rewritten from it), an item in the menu, and live apply in `apply_settings` (ui.cpp): no
  setting may need a restart. Module `set_config` functions are called again on every change,
  so they must not reset state (see route::set_config).
- **Injected buttons are added after the mod's own filter** (input.cpp), so the mod button and
  chords never see them, and the player's stick always wins over auto-walk.
- **UE4SS is disabled** (2026-12-08): its loader is `Sandfall\Binaries\Win64\dwmapi.dll.ue4ss-off`.
  It had been left running since the exploration phase, with the E33Explore Lua script calling
  FindAllOf("Widget") plus two UFunction calls per widget every 250 ms on the game thread. That
  stalled every input, game and mod alike, and survived turning our mod off. Rename it back to
  `dwmapi.dll` only for a deliberate exploration session, and disable it again afterwards.
- **Interrupting is decided in speech::speak, not by callers.** The first line within 50 ms of a
  player press (input layer calls speech::note_press) interrupts; everything else queues. Pass
  urgent=true only for a fault, the speech reset, confirmation dialogs (they stop the game until
  answered) and each new conversation line (so skipping through keeps up): the player's call,
  2026-12-14.
- **A page that focuses before it activates is still being built.** Its focus lines wait for its
  activation (CommonActivatableWidget bIsActive), and only the last is said: the skill tree's
  LoadCharacter focuses two nodes in turn before the panel activates (focus.cpp `Held`,
  2026-12-15). Prefer such script-grounded signals to timing rules.
- **Read the game's logic before asking for a test.** `tools/assetdump` exports any asset with its
  Blueprint bytecode, and `kismet.py` prints it as pseudo-code (see its README). Use it to answer
  "when does X show / hide / get called" before guessing from the SDK dump or adding diagnostics.
- **`[pe] first call` lines are logged once per function per session,** not per call. One such
  line means "this ran at least once", never "this ran once". Count the effect it causes instead
  (e.g. `subtitle ->` lines). Misreading it led to a needless polling rework, reverted (2026-12-14).
- **Hidden widgets still hold text, often spoilers.** The game fills a widget and then hides it
  rather than leaving it empty: Gustave's weapon cards hold Verso's passives in a collapsed list,
  the journal holds locked entries' names (2026-12-15). Every reader checks visibility of what it
  reads and of the box it sits in; `dynamic_entries` returns only shown entries of a shown box.
- **Prefer events to polling.** With the scripts readable, find the game event that marks the
  moment (a widget filled, an animation finished) and hook it, rather than polling and waiting for
  text to settle. First confirm in a log that the event passes through the ProcessEvent hook:
  calls a Blueprint makes inside its own script don't (the title card's SetTitleParameters never
  did; its PreConstruct did). Poll only when there's no such event, and keep anything a poll calls
  free of side effects (the victory screen's review was reset on every poll, 2026-12-10). Much of
  the mod predates the asset dump (2026-12-09): its polling, settle timers and guesses are worth
  re-checking against the scripts whenever that code is touched.
