# Changes

Player-facing changes, newest first.

## Unreleased

- New setting: Scanner range, from 25 to 150 metres. If you're updating, it stays at 150.
- Fixed: flags you've used could be missing from the scanner.
- Exits you've found stay in the scanner at any distance.
- The scanner's Places category is now Flags. Exits and marks have their own.
- Exits in the same level now have different names.
- Explore sounds keep playing while you use guide or autowalk.
- New sound when you reach a waypoint while using guide.
- The sound glossary is now a mixer: left and right change a sound's volume. The volume for all sounds is there too.
- Beeps when a cutscene starts and when you have control again. You can turn them off in Verbosity.
- The scanner sorts things sooner as you walk about.
- Autowalk gets stuck less and finds routes faster.
- Better routes through narrow and layered places.
- Fewer false "no way found" messages.
- The scanner lists some things to shoot for a side quest that it used to miss.
- The scanner no longer lists two chests before they're there.
- The dodge and parry cue covers 29 more attacks. Most are untested in fights.
- Fixed: the cue was late for two boss attacks, and played when an enemy only hurt itself.
- Removed the sounds for parry-only and dodge-only attacks, as the game has none.

## 0.2.0 (2026-12-29)

This release is mostly about playing on the keyboard. It also adds autoaim and reads the game's rebinding pages.

### Keyboard

Blame the mod developer for not doing this before. He forgot, because he's primarily a controller boy.

- Autowalk works without a controller.
- New default keys. If you're updating, you keep yours; to get the new ones, delete the [keyboard_commands] part of
  `paintedaccess.ini`.
- Fixed: the keys for the review lists and several battle commands did nothing.
- Mod commands can use Control, Alt and Shift with another key.
- The ledge guard and the jump assist work on the keyboard.
- The mod says "Walking" and "Running" when you switch. The game's Toggle Walk is on Left Control, so you might want to move it.
- NVDA's own commands work while the mod's settings are open.

### Buttons and settings

- The game's rebinding pages are read.
- Guide, autowalk, the jump assist and prompts follow the buttons you've set in the game.
- The game's descriptions of its settings are read.
- "Press Any Button" is read when the game starts.

### Autoaim and what's spoken

- New assist, off at first: Autoaim for shots.
- Big targets stay in the list as long as any part of them can be hit.
- New settings category, Verbosity, with a setting to read skills and items every time you open them.
- Interaction prompts say what they're for. You can turn that off in Verbosity.

### Getting around

- Autowalk can cross spinning wheels, though it may take a few tries.
- Guide's beacon is lower when it's behind you.
- The ledge guard keeps you from drifting off narrow beams, and holds you back at a sprint jump if you aren't sprinting.
- Autowalk is better at narrow beams, running jumps and long falls.
- Autowalk no longer slows down after a sprint or changes its route in the middle of a jump.

## 0.1.0 (2026-12-28)

Initial public release.

## Before the first release

What was built during development, in short. **Spoilers:** it names a few characters and places.

### Speech and menus

- Menus, settings, dialogs, tutorials, notifications and loot are read, with positions in lists.
- Conversations, subtitles and the party's lines while exploring are read. Each can be turned off.
- Character, attributes, skills, Pictos, Lumina, weapons, wardrobe and skill tree pages are read, with review lists for the details.
- Shops, the Curator, expedition flags and the victory screen are read.
- Descriptions of what weapons, outfits and haircuts look like.
- Commands to repeat the last line, hear the buttons on this screen, and hear what you can spend.
- Speech is also sent to braille displays.

### Battle

- Turns, targets, skills, damage, critical hits, weaknesses, statuses and defeats are read.
- Review lists for every fighter, the turn order and a damage log.
- Each character's own gauge and the gradient charges are read.
- Sounds and spoken results for quick time events, jump counters and gradient attacks.
- Free aim has tones that lead to the target, and lets you pick enemies and parts.

### Getting around

- A scanner for people, objects, exits, enemies and more, sorted by the way there. You can hide things in it.
- Guide leads you to a target, and autowalk takes you there, with jumps, climbs, ropes, grapple points and doors.
- Explore sounds for walls, ways on and things nearby.
- A ledge guard that warns of drops and holds you back.
- Marks you can place and name.
- Commands for where you are, the objective, and turning the camera to a compass point.
- The world map is read, with guide and autowalk there, and guide while riding Esquie.
- Guide and autowalk can drive Pétanks to their bases.
- Support for the Gestral Beach minigames.

### Assists, all off at first

- Wider dodge and parry windows, and a cue for when to press.
- Longer strike reach and a strike range ping.
- Enemies that don't wander, or notice you less.
- Help with jumps, and travel on the world map.

### The mod itself

- A settings menu in the game, where every command can be rebound.
- Sounds you can swap for your own.
- An installer, and a check for updates.
- DualSense and DualShock 4 controllers work without Steam Input.
