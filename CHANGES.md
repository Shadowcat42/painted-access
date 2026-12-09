# Changes

Player-facing changes, newest first.

## Unreleased

- The mod is now called **Painted Access: For Those Who Come After** (Painted Access for short).
  Its files are `paintedaccess.ini` and `paintedaccess.log`; an existing `e33access.ini` is renamed
  on first start, so settings carry over. The old `e33access.log` can be deleted.

- Mod commands respond faster: they were picked up on the readers' 100 ms poll, adding up to a
  tenth of a second; they now run about every frame.

- Fewer stalls: the battle is picked up from the game's own battle calls instead of searching every
  object; button names come from the game's live input list (one full scan per session, not every
  few seconds or every pause); skill buffers are read once when a wheel opens, not on each flick;
  the log is written from a background thread. Investigation logging removed. Each part of the
  mod's frame work is timed, and anything over 4 ms is logged by name.

- Review buffers change with the situation, as in Say the Spire: while a skill, item or gradient
  wheel is open, its skills come first (left/right), each with its heading and then its
  description a sentence at a time (down/up), followed by the fighters as usual. Opening or
  closing a wheel starts the buffers over. Skills no longer say "2 left": the count is only read when the game
  shows its box (it's meant for items).

- Quieter battles: the target is read only while you're choosing one (the game's highlighted
  character also moves during enemy turns and attacks); an attack is one line, heard before the
  next turn instead of being cut off by it.
- Damage is read as bare numbers, for party members too: "Mime, 2, 2, 1, 1, 92% health". A new
  `[combat]` setting, `damage = each` (every hit, the default) or `total` ("Mime, 6, 92% health").
- Break bar: in the enemy's review list ("Break bar 40%"), and "Mime, break bar full" when it fills.
- Status effects are now named in the review lists (the reader used the wrong property name, so
  every status was skipped and "No status effects" was said even when stunned).

- Fixed: a battle right after another one (the mime after Sophie's duel) wasn't read at all.

- Enemy HP is spoken the way the game shows it, as a bar: "Sophie, 63% health"; when hit, the
  damage number the game pops up comes first ("Sophie, 123 damage, 63% health"). Party HP stays
  in numbers, as on the portraits.

- Battle review lists (prototype). Hold Share and flick the right stick: left/right moves between
  fighters (party, then enemies, in screen order), down/up through the fighter's details: HP, AP,
  shield when there is one, the character's mechanic (Gustave: "Overcharge, 3 of 10"), and status
  effects by name. One flick is one step; holding doesn't repeat. While Share is held the game
  doesn't see the right stick. Keyboard: [ ] and Page Up / Page Down.
- "mod" is no longer spoken when Share is held (announce_mod_layer now defaults to off).

- Less repetition in battle: the action wheel is read once per battle (again only if it changes);
  a skill wheel opened again unchanged says just its name; a target is read once per turn.
- Interaction prompts are read with their button ("Square, Interact"), and the guide no longer
  adds its own "Square to interact" on arrival.

- Every loot pop-up is read (only one of the game's 13 kinds was; chest currency was silent).
- Skill wheels now read their skills (the reader looked for the wrong widget name). Each turn
  also logs every fighter's shield, break bar, statuses and character mechanic, to design the
  combat reader from real data (docs/combat-reader.md).

- Guide: a new direction is said the moment it changes; distance is along the route. The route now starts from the floor
  you stand on (it sometimes snapped to a walkway above), and a route is followed only when
  it reaches the target; otherwise the guide points straight at it, as before.
  Arriving at a trigger zone no longer says to press Square.

- Combat menus (untested): every turn reads the action wheel with its buttons ("Cross, Attack;
  Square, Skills; ..."); the skill, item and gradient wheels are read when they open or switch
  column, each with its button, AP cost, stock and availability. Share plus Cross, or backslash,
  reads the battle timeline. Button icons in tutorials ("Press R1 to Parry") are read using the
  game's own bindings. Max HP is read, and the victory screen is read once.

- Mod commands. Hold Share (about 150 ms) and press a button; a quick tap of Share still pauses.
  The D-pad is left alone. Keyboard keys do the same without holding anything. Share plus
  Options, or F1, speaks every binding. All of it can be changed in `paintedaccess.ini`, written next
  to the mod on first start, including what each button is called (PlayStation names by default,
  Xbox names or your own words if you prefer).
- Navigation (untested): a scanner of nearby people, objects, exits and enemies, read with
  distance and direction relative to the camera; guided walking along the walkable path to the
  chosen one, with spoken turns; and optional auto-walk there.

- First pass at everything else (untested): confirmation dialogs; dialogue lines with the
  speaker's name; tutorials, notifications, area names and interaction prompts; load-game
  heading; and in combat, the enemies at battle start, whose turn it is with HP and AP, the
  selected target, HP changes and defeats.

- Menu speech: title-screen buttons and settings rows are read with their label, value,
  "unavailable" when locked, and position. Changing a setting reads just the new value. Moving to
  another settings tab says the tab's name first. The mouse pointer no longer causes extra speech.
- The game window is brought to the front at startup, so keyboard and controller work without
  a mouse click first.
- Project scaffold: speech output, logging, version gate.
