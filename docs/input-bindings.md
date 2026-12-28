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
Menu, on the same pages. Describe: Menu, with a weapon, outfit or haircut
focused. The rest work everywhere. A press
with nothing to do says nothing (also the user's call: those inputs are free for other commands
there later); the log has "[input] nothing to do here for ...".

| Command | Controller (hold Select, then) | Keyboard |
|---|---|---|
| next item / previous item (while aiming in the world: next / previous target in reach) | R1 / L1 | `]` / `[` |
| next category / previous category | R2 / L2 | Page Down / Page Up |
| where is it (selected item's distance and direction) | X | `\` |
| guide me (spoken turns along the path; again to stop) | Square | Home |
| autowalk (again to stop) | Triangle | End |
| where am I: level, nearest used flag, ways on in sight | D-pad left | `N` |
| facing (compass) | R3 | Insert |
| snap camera to compass | right stick up | none |
| snap camera left / right (next compass point) | right stick left / right | none |
| ledge guard on/off | D-pad up | F6 |
| objective (story point) | D-pad right | F8 |
| settings menu (anywhere) | Start | F2 |
| help (anywhere): the commands that work right now; the settings menu's last entry reads them all | none | F1 |
| repeat last line (anywhere); includes conversation and subtitle lines turned off in settings | Circle | F3 |
| buttons on this screen (anywhere): every prompt the game shows there | D-pad down | F7 |
| reset speech | L3 | F9 |
| next / previous fighter, in battle (review lists); next / previous section on the victory screen and the menu pages (character, skills, skill tree, pictos) | right stick right / left | `]` / `[` |
| next / previous detail of that fighter, or line of that section | right stick down / up | Page Down / Page Up |
| HP, in battle: the current character's; on an enemy's turn, each party member's | X | `\` |
| AP, in battle: the same way | Square | Home |
| character gauge, in battle: the same way (Overcharge, Stains, Stance, Charges, Rank, Mask) | Triangle | End |
| what you have to spend, on the menu pages with buffers: see below | X | `\` |
| describe the focused weapon, outfit or haircut: what it looks like (`src/ui/looks.cpp`) | Square | Home |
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

Categories: Speech, Controller (mod button, hold time), Combat, Navigation (autowalk does jumps,
ledge guard, guide beacon, sound cue volume, direction words, climbing walls, explore sounds),
Assists, Controller commands, Keyboard commands, Sound glossary, Updates, Help. A binding is set by pressing the new input (a controller button can be held instead); an input another command
uses in the same context moves to that command (they swap). Escape or Circle cancels. Each
change takes effect at once and is saved to `paintedaccess.ini`, which is rewritten without any
comments of your own.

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
