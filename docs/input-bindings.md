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

**Mod button (decided):** hold Create/Share for about 150 ms to enter the mod layer; a shorter tap is
passed to the game as a normal press (pause). The D-pad stays entirely free.

## Mod commands (defaults; change them in `paintedaccess.ini`)

| Command | Controller (hold Share, then) | Keyboard |
|---|---|---|
| next item / previous item | R1 / L1 | `]` / `[` |
| next category / previous category | R2 / L2 | Page Down / Page Up |
| where is it (selected item's distance and direction) | Cross | `\` |
| guide me (spoken turns along the path; again to stop) | Square | Home |
| walk there (auto-walk; again to stop) | Triangle | End |
| stop | Circle | Delete |
| facing (compass) | R3 | Insert |
| help (every binding) | Options | F1 |
| reset speech | L3 | F9 |
| timeline, in battle (who acts now and next) | Cross | `\` |
| next / previous fighter, in battle (review lists) | right stick right / left | `]` / `[` |
| next / previous detail of that fighter | right stick down / up | Page Down / Page Up |

Buttons pressed while Share is held never reach the game, even if Share is let go first.

## Keyboard keys the game uses (outside debug and photo mode)

A C D E F G M O P Q R S T W X Z, 1, Space, Tab, Escape, arrows, Left Shift/Ctrl/Alt, mouse.
Debug-only contexts also use the numpad, I, U, V, Y, comma, period, divide, add and Right Ctrl.

Free for the mod: B, H, J, K, L, N, 2 to 0, brackets, semicolon, apostrophe, backslash, F-keys,
Home, End, Page Up, Page Down, Insert, Delete.

## The game's own input setup (live dump, 2026-12-08; the dump code was removed afterwards)

- Parry (R1), dodge (Circle), jump (Cross), gradient counter, jump counter, QTE and skill buttons:
  plain Pressed triggers, no modifiers. They fire on the frame the press is seen.
- Fire on release: dialogue confirm, leave and auto-skip; pause menu; game menu; sprint.
- Hold: flee and skip turn (1 s, once), heal party (1 s), camera hold (0.5 s); camera tap 0.2 s.
- Debug bindings ship behind a modifier chord: DebugTeleport on the numpad, DebugRequestAutoSave (C),
  DebugForceLoadLastSave (V). Whether the chord is ever active in the retail game is unknown.
- CommonInput thrashing protection: more than 30 input-method switches in 3 s triggers a 1 s cooldown.
