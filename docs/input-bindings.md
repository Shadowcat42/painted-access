# The game's default input bindings

Dumped from the game's Enhanced Input mapping contexts at run time (2026-12-07, build 2025-12-01;
the `[input]` lines in `paintedaccess.log`). Menu navigation (D-pad/stick to move, Cross/Circle to confirm
and back, L1/R1 for tabs) is CommonUI's own input data, not in these contexts.

## Controller (PlayStation names; engine key name in brackets), outside debug and photo mode

| Button | Used for |
|---|---|
| Cross (FaceButton_Bottom) | jump; battle: attack / third skill / QTE / jump dodge; dialogue confirm |
| Circle (FaceButton_Right) | stance; battle: dodge, cancel aim; dialogue leave |
| Square (FaceButton_Left) | interact; world map mount; battle: skills / second skill |
| Triangle (FaceButton_Top) | heal party, team status; battle: items / first skill |
| L1 | walk (`IMC_Default`); world map fly down |
| R1 | walk / strike in world; battle: parry; world map fly up |
| L2 | aim; battle: free aim, skill column left; minimap zoom |
| R2 | sprint; battle: shoot, counters, gradient, skill column right |
| L3 | sprint, switch character; battle: flee |
| R3 | camera reset; battle: skip turn; minimap centre on objective |
| Create/Share (Special_Left) | pause; ragdoll |
| Options (Special_Right) | game menu; dialogue auto-skip |
| D-pad up | minimap / world map |
| D-pad down | camp (world map) |
| D-pad left | looking direction |
| D-pad right | battle target right only (the left stick also targets); nothing in exploration |

**Mod button (decided):** hold Select (Create/Share) for about 100 ms to enter the mod layer; a
shorter tap is passed to the game as a normal press (pause). The mod speaks the classic PlayStation
names: X, Circle, Square, Triangle, Select, Start (the ini keeps its ids: cross, share, options).

## Mod commands (defaults; change them in the settings menu or `paintedaccess.ini`)

The player's own layout, made the defaults on 2026-12-12 (2026-12-17: Stop dropped, since guide
and autowalk stop when pressed again; repeat moved to Circle; help left to the settings menu and F1).
D-pad left is "where am I" (2026-12-23); an ini that already has another command there keeps it, and
"where am I" then has only its key. In the settings menu the commands are grouped: Navigation, Explore
and marks, Battle and menu pages, General.

The keyboard's defaults are the player's own layout too, since 2026-12-29 (an ini keeps the keys it has). Only the camera
turns differ: the player had Shift+A and Shift+D, but with Left Shift held to sprint, the game's default, those turn instead of
stepping sideways. Alt is free: Left Alt is `StanceAction` in `IMC_Default`, and the character's script for it is empty. Ctrl+`/` also toggles the game's walk while that's on Left Ctrl; autowalk sets running back.

**Held buttons (2026-12-25, the user's idea).** With Select held, a button pressed and the same button held for half a
second (`core::kChordHoldMs`) are two bindings (`core::Chord`), and any command can be on either: `hide_item = hold cross`.
A button that has a held command where the player is (`tell_holdable`) acts when let go, or when Select is; every other
one acts as it goes down, so X in battle (HP) doesn't wait. Setting one in the menu: hold the button instead of
pressing it. Keyboard keys have no holds. Not tried in the game yet.

Each command works in one or more situations (`CommandContext`, `src/core/config.h`), and only one
situation is on at a time (`core::context_now`, `src/core/play_state.h`), so commands with none in
common can share a button:

- **Menu**: the victory screen and the pages with buffers, first of all; and whenever the player
  isn't free to move (`route::held_reason`: menus, shops, conversations, cutscenes, pause) or has no
  character (loading).
- **Battle**: a battle is on.
- **World**: walking freely, and on the world map screen, where next / previous item step through places.

Scanner, guide, autowalk, camera, ledge guard, objective, explore and mark commands: World. Next /
previous fighter and detail: Battle and Menu (one set for both, the user's call, 2026-12-22; in a
menu without buffers they do nothing). HP, AP and character gauge: Battle. What you have to spend:
Menu, on the same pages. Describe: Menu, with a weapon, outfit, haircut or
skill focused. The rest work everywhere. A press
with nothing to do says nothing (also the user's call: those inputs are free for other commands
there later); the log has "[input] nothing to do here for ...".

| Command | Controller (hold Select, then) | Keyboard |
|---|---|---|
| next item / previous item (while aiming in the world: next / previous target in reach) | R1 / L1 | `.` / `,` |
| next category / previous category | R2 / L2 | `]` / `[` |
| where is it (selected item's distance and direction) | X | `/` |
| guide me (spoken turns along the path; again to stop) | Square | Shift+`/` |
| autowalk (again to stop) | Triangle | Ctrl+`/` |
| where am I: level, nearest used flag, ways on in sight | D-pad left | `N` |
| nearest unexplored spot, selected; again within 8 s: the next nearest | hold D-pad left | Shift+`N` |
| facing (compass) | R3 | Insert |
| snap camera to compass | right stick up | none |
| snap camera left / right (next compass point) | right stick left / right | Alt+A / Alt+D |
| ledge guard on/off | D-pad up | F6 |
| objective (story point) | D-pad right | F8 |
| settings menu (anywhere) | Start | F2 |
| help (anywhere): the commands that work right now; the settings menu's last entry reads them all | none | F1 |
| repeat last line (anywhere); includes conversation and subtitle lines turned off in settings | Circle | `` ` `` |
| buttons on this screen (anywhere): every prompt the game shows there | D-pad down | F7 |
| reset speech | L3 | F9 |
| next / previous fighter, in battle (review lists); next / previous section on the victory screen and the menu pages (character, skills, skill tree, pictos) | right stick right / left | Ctrl+Right / Ctrl+Left |
| next / previous detail of that fighter, or line of that section | right stick down / up | Ctrl+Down / Ctrl+Up |
| HP, in battle: the current character's; on an enemy's turn, each party member's | X | H |
| AP, in battle: the same way, then the party's gradient charges | Square | M |
| character gauge, in battle: the same way (Overcharge, Stains, Stance, Charges, Rank, Mask) | Triangle | G |
| what you have to spend, on the menu pages with buffers: see below | X | `\` |
| describe the focused weapon, outfit, haircut or skill: what it looks like (`src/ui/looks.cpp`) | Square | Home |
| explore sounds on/off (wall hum and pings; docs/navigation.md, Explore mode) | right stick down | L |
| drop mark (then type its name; Enter saves, Escape cancels) | none | K |
| delete the selected mark (press twice) | none | J |
| rename the selected mark | none | H |
| hide or unhide the selected person, object or exit | hold X | Delete |
| travel to the selected entrance, on the world map (press twice; the `map_travel` assist, docs/assists.md) | hold D-pad right | B |

Buttons pressed while Select is held never reach the game, even if Select is let go first.

**What you have to spend** (`review::speak_resource`, the user's idea, 2026-12-22) says only what the
page shows: Chroma in a shop, on the game menu's first page and in the inventory; Chroma Elixirs on
the flag's menu; skill or attribute points on their pages, and the reset item while a reset is
offered; the Lumina points left on the Lumina page, and used of all on the character and Pictos pages;
at the Curator, the materials owned for the focused weapon, for Lumina, or for the focused tint. A
page that spends nothing says "Nothing to spend here". A new page that spends something gets its line
in `resource_of` (review.cpp).

## Settings menu

Hold Select and press Start (or F2) to open it; the same again closes it. While it's open the
game sees neither the controller nor the keyboard (Alt+Tab and the Windows keys still work), and
inputs still held when it closes stay hidden until released. The game is not paused.

| | Controller | Keyboard |
|---|---|---|
| move | D-pad up / down | Up / Down |
| change a value | D-pad left / right, or X | Left / Right, or Enter |
| open a category; set a binding | X | Enter |
| back; close at the top | Circle | Escape |
| unbind a command | Square | Delete or Backspace |
| close | Start | F2 |

Categories: Speech (General, Battle, Navigation), Controller (mod button, hold time), Navigation (autowalk does jumps,
ledge guard, guide directions, sound cue volume, direction words, climbing walls, explore sounds),
Assists, Controller commands, Keyboard commands, Sound glossary and volumes, Updates, Help. A binding is set by pressing the new input (a controller button can be held instead); an input another command
uses in the same context moves to that command (they swap). Escape or Circle cancels. Each
change takes effect at once and is saved to `paintedaccess.ini`, which is rewritten without any
comments of your own.

## Moving the character without a controller

Autowalk's stick and buttons are put on the player's pad, inside the hooks. With no pad connected the game stops asking
for one, so they reach nobody (`input::pad_live()` is false; log of 2026-12-29: no `[pad]` line, "auto-walk made no progress"). Then `src/ui/drive.cpp` does it:

- walk, jump, run: `EnhancedInputLocalPlayerSubsystem.Start/Update/StopContinuousInputInjectionForAction` on
  `RightMovementAction` / `ForwardMovementAction` (or `IA_CustomMovement_...` on a climbing wall), `JumpAction` and
  `SprintAction`, each only while a context that's on has it. No dead zone: that's on the pad's keys, not on the action. Continuous, because
  the mod's tick (about 16 ms) can miss game frames.
- interact: a press of the player's own key (`SendInput`), since the prompt is a CommonUI button and listens for the key.

A fresh press of a movement key counts as the player taking over, with or without a pad. `[drive] feeding ...` in the log
says when an action starts being fed. The jump assist and the ledge guard take the keyboard's keys through the
hook (docs/assists.md, docs/navigation.md). Which way a movement key pushes is read from its mapping: `InputModifierNegate` is
back or left; `[bindings] movement keys: W forward S back ...` says what was read, `?` if it wasn't clear.

## Keyboard combinations

A key is stored with what's held (`core::kKeyCtrl`, `kKeyAlt`, `kKeyShift`), written `ctrl+up`. An exact combination wins;
if none is bound the plain key's command runs, so holding Shift to run changes nothing (`core/key_presses.h`). Arrows need a
modifier. Alt+F4, Ctrl+Alt+Delete and Shift with a numpad digit are refused. The keyboard hook keeps the key of a bound
combination from the game everywhere, also where its command rests, but only when it goes down with the modifier held
already: one the game has seen go down must be seen let go. The modifiers themselves reach the game (Left Ctrl is Toggle Walk by default).

## The screen reader's keys (2026-12-29, played the same day)

In the mod's menus and text prompts the keyboard hook takes every key, and it runs before NVDA's. Caps Lock, Insert and whatever goes
down with them are let through (`core::ReaderKeys`), there and past bound combinations and the jump assist's held key.
Ctrl and its combinations go through the menus too (`core::menu_lets_through`), for other programs' hotkeys such as OBS's; not
with the keys the menu uses itself, not a combination bound to a command, nor anything while the menu waits for a key to bind.
While the menu waits for a key to bind, Insert is taken: it can be one. Ctrl and Shift alone then stay the menu's.

## The player's own bindings

The game's rebinding (Controls page) is Enhanced Input's: `EnhancedInputLocalPlayerSubsystem.UserSettings`, its current profile in
`SavedKeyProfiles`, and there `PlayerMappedKeys`, a row per name ("Jump") with each binding's `DefaultKey` and
`CurrentKey`. The mapping contexts keep showing the defaults. `bindings.cpp` reads an action's keys from the live list
(`EnhancedPlayerInput.EnhancedActionMappings`, remaps applied) and, for a context that's off, from the profile by default
key (`core/key_rows.h`). Several actions can share a name (the skill columns), and one action can have several names
(`JumpAction` is "Jump" on foot and "EsquieTakeOff" riding).

**Never name or press a fixed button for something the player can move.** What the mod does in the world goes through
`bindings::Deed` (Jump, Sprint, Interact): `pad_button` to press, `for_deed` to say. Ladders, ropes, grapples, climbing
walls, doors and rides are all Interact. Menu confirm and back, dialogs and pause can't be moved.

- Select and the right stick can't be bound (the boxes' EscapeKeys), so the default mod button is safe.
- The log has `[bindings] controller: jump ..., sprint ..., interact ...` when they change, and `[input] input settings
  found, jump's row has N keys` at the title.
- The mod's own keyboard keys aren't hidden from the game: one bound to a game action too does both.

## Keyboard keys the game uses (outside debug and photo mode)

A C D E F G M O P Q R S T W X Z, 1, Space, Tab, Escape, arrows, Left Shift/Ctrl/Alt, mouse.
Debug-only contexts also use the numpad, I, U, V, Y, comma, period, divide, add and Right Ctrl.

Free for the mod: B, H, J, K, L, N, 2 to 0, brackets, semicolon, apostrophe, backslash, F-keys,
Home, End, Page Up, Page Down, Insert, Delete.

## The game's own input setup (live dump, 2026-12-08; the dump code was removed afterwards)

- Parry (R1), dodge (Circle), jump (Cross), gradient counter, jump counter, QTE and skill buttons:
  plain Pressed triggers, no modifiers. They fire on the frame the press is seen.
- Fire on release: dialogue confirm, leave and auto-skip; pause menu; game menu; sprint.
- Sprint is held by default; the game's options can make it a press instead
  (`ConfigurableGameUserSettings.GetEnableHoldInputToSprint`).
- Hold: flee and skip turn (1 s, once), heal party (1 s), camera hold (0.5 s); camera tap 0.2 s.
- Debug bindings ship behind a modifier chord: DebugTeleport on the numpad, DebugRequestAutoSave (C),
  DebugForceLoadLastSave (V). Whether the chord is ever active in the retail game is unknown.
- CommonInput thrashing protection: more than 30 input-method switches in 3 s triggers a 1 s cooldown.

## PlayStation controllers read directly

From the exe's code (Steam build 23765773, 2026-12-28; not tried with a controller yet). Unreal's WinDualShock module is in
the exe with Sony's pad library (scePad) linked in, and knows the DualSense (USB id 054C:0CE6), DualSense Edge (0DF2) and
DualShock 4 (05C4, 09CC, 0BA0). A pad that Windows shows as itself is read this way and never reaches XInput. The mod hooks
the two functions the game polls and runs their snapshots through the same code as XInput's (`core/sony_pad.h`).

- **Create has no key in the game there.** Sony's library reports it (bit 0), but the module gives it no Unreal key. The
  click of the touchpad (bit 20) is `Gamepad_Special_Left`, which is pause. The mod takes both as Select, and passes a tap
  on as the click.
- `scePadRead(handle, data, count)` returns how many snapshots, oldest first, and the game uses the last;
  `scePadReadState(handle, data)` is asked when there's none. The game asks for four handles, connected or not
  (`connected`, offset 0x4C).
- With Steam Input the pad is an XInput one. If it ever comes both ways, `core/pad_arbiter.h` lets one count at a time.
  The log's `[pad]` lines say which kinds are there.
- **For a new build:** the two addresses go in `core/game_versions.h`. `scePadRead` is the only function that starts
  `48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 80 3D ?? ?? ?? ?? 00 41 8B F8 48 8B DA 8B F1`. `scePadReadState` was right
  after it, at +0xD0. Its start is shared by others: check that it returns 0 at the end and that the same function
  calls both. Without them (0) the mod says so in the log and those pads need Steam Input. The 2025-12-01 build has none,
  as its exe is no longer here.
