# Painted Access: For Those Who Come After

A mod that makes **Clair Obscur: Expedition 33** playable with a screen reader, for blind players.
It reads the game's menus, conversations and battles through your screen reader, and helps you find
your way through its world by speech and sound.

**Status: early release, still in development.** Most of the game's screens are read, and exploring and
fighting work. So far it has only been played in the earlier parts of the game, so expect rough
edges, more of them the further you get. See [What to expect](#what-to-expect).

## What it does

- **Menus:** the title screen, settings, saves and the game's own menus (characters, skills,
  weapons, Pictos, Lumina, attributes, shops, the expedition flag) are read as you move, with
  each item's value and position. Details can be reviewed a line at a time.
- **Conversations:** dialogue, choices, subtitles, the party's talk while exploring, tutorials and
  notifications. Conversations and subtitles can be turned off, if you'd rather hear only the voices.
  With conversations off, lines without any sound are still read. Some characters, such as gestrals, only make
  noises: repeat last line (hold Select and press Circle, or the grave accent key) reads what they say.
- **Battles:** whose turn it is, targets, skills and their costs, damage, critical hits, weaknesses
  and status effects. Review every fighter, the turn order and a log of the hits. Sounds mark
  quick time events, aiming, and attacks that need a gradient counter or a jump.
- **Finding your way:** a scanner lists people, things to pick up, exits, enemies and more. Pick one
  and ask where it is, have the mod guide you there by speech, or let it walk you there. Routes
  include jumps, ladders, ropes, grapples and climbing walls. It works on the world map too, though
  that part has had less testing.
- **Exploring on your own:** optional sounds for the walls, people, enemies and things around you, a
  ledge guard that stops you at drops, a compass, and your own named marks. Pétanks, the creatures
  that run away from you, can be chased by ear.
- **Free aim:** a tone leads you to the target, in battle and while exploring, and you can step
  through what's there to shoot.
- **Assists:** optional help beyond what a sighted player gets, such as wider dodge and parry
  windows, a sound shortly before a hit lands, or enemies that don't notice you. All of them are off
  until you turn them on.

Apart from the assists, the mod aims to tell you what a sighted player can see, and not to give away
what the game hides.

## What you need

- Clair Obscur: Expedition 33 on Windows. Development and testing are on the Steam version; other
  versions haven't been tried.
- A game build the mod knows. After a game patch it may say that it doesn't know the build and stay
  off until an update is out. The builds it knows are in
  [game_versions.h](src/core/game_versions.h).
- A screen reader. It's tested with NVDA. Speech goes through
  [Prism](https://github.com/ethindp/prism), which supports others too, such as JAWS. What the mod says is
  shown in braille as well, if your screen reader does braille through Prism (NVDA and JAWS do).
- A controller is recommended: an Xbox one, or a DualSense or DualShock 4, with or without Steam Input.
  Keyboard works too, but has had less testing.

The game's text is read in the language you play in. What the mod says itself is in English only.

## Installing

Download `PaintedAccess-Setup-<version>.exe` from the
[releases page](https://github.com/Shadowcat42/painted-access/releases) and run it. Windows may say
"Windows protected your PC", because the installer isn't signed: choose More info, then Run anyway.
It asks for administrator rights, as Steam's games folder usually needs them.

The installer is one window. The game folder is filled in when Steam knows where the game is;
otherwise type it, or choose Browse. It's the folder that holds the `Sandfall` folder, for example
`C:\Program Files (x86)\Steam\steamapps\common\Expedition 33`. Three radio buttons say
whether the mod downloads [ready-made maps](#ready-made-maps) (about 120 MB). Then choose Install.

To install by hand instead, unzip `PaintedAccess-<version>.zip` into
`Sandfall\Binaries\Win64\` in the game folder.

`version.dll` goes next to the game's exe, because Windows looks for it there. Everything else is in
the `paintedaccess` folder beside it: your settings and log, the sounds, the ready-made maps, and this readme. Its `data` folder holds what the mod
remembers, such as your marks and hidden items.

When you start the game, you should hear "Painted Access" with its version number, then "loaded."

## Controls

On a controller, hold Select (Create or Share on newer PlayStation controllers, View on Xbox) and
press another button. A quick tap of Select still does what it does in the game. On a DualSense or
DualShock 4 without Steam Input, clicking the touchpad works as Select too. On the keyboard,
the mod's keys work by themselves.

Left Control switches between walking and running (Toggle Walk). That's the game's default. You might want to move it, in
the game's settings: Controls, Edit Bindings. On a controller it's on L1.

The mod uses PlayStation button names. To hear Xbox names, open the mod's settings, Speech.

**Anywhere**

| Command | Hold Select and press | Keyboard |
|---|---|---|
| Mod settings; every command can be changed there | Start | F2 |
| Say the last line again | Circle | `` ` `` (left of 1) |
| Buttons the game shows on this screen | D-pad down | F7 |
| Help: the commands that work where you are | none | F1 |
| Reset speech | L3 | F9 |

**Exploring**

| Command | Hold Select and press | Keyboard |
|---|---|---|
| Next or previous item; while aiming, next or previous target | R1 or L1 | period or comma |
| Next or previous category | R2 or L2 | `]` or `[` |
| Where is the selected item | X | `/` |
| Guide me to it (again to stop) | Square | Shift+`/` |
| Walk me to it (again to stop) | Triangle | Ctrl+`/` |
| Current objective, and select the way to it | D-pad right | F8 |
| Where am I: the nearest place with a name, and the ways on from here | D-pad left | N |
| Nearest spot you haven't explored yet; again for the next nearest | hold D-pad left | Shift+N |
| Which way am I facing | R3 | Insert |
| Turn the camera to the nearest compass point | right stick up | none |
| Turn the camera to the next compass point, left or right | right stick left or right | Alt+A or Alt+D |
| Ledge guard on or off | D-pad up | F6 |
| Explore sounds on or off | right stick down | L |
| Make, rename or delete a mark | none | K, H or J |
| Hide or unhide the selected person or thing | hold X for half a second | Delete |
| On the world map: travel to the selected entrance, with that assist on (press twice) | hold D-pad right for half a second | B |

The game's own Expedition Status (Triangle, or Q) is read too: health, Chroma Elixirs, area and objective.
While it's up, hold the same button to heal the party with an elixir, or tap it to close the panel. It closes
by itself after 10 seconds.

The scanner's categories are Everything, People, Objects, Exits, Enemies, Story triggers, Flags, Marks and
Hidden. Hidden lists what you've hidden in this level; it stays out of the other categories and the explore sounds.
Flags are the expedition flags you've used, by the name of their area. They, your marks and the exits you
know are listed at any distance. With explore sounds on, a fork plays a sound towards each way on that's in sight.

**In battle, and for reviewing menu pages**

| Command | Hold Select and press | Keyboard |
|---|---|---|
| Next or previous fighter, or section | right stick right or left | Ctrl+Right or Ctrl+Left |
| Next or previous line | right stick down or up | Ctrl+Down or Ctrl+Up |
| In menus: how much you have to spend (Chroma, points, materials) | X | `\` |
| In menus, on a weapon, outfit, haircut or skill: what it looks like | Square | Home |
| In battle: the current character's HP | X | H |
| In battle: their AP, and the party's gradient charges | Square | M |
| In battle: their own gauge | Triangle | G |

In free aim in battle, next and previous fighter pick the enemy, and next and previous line the
spot on it to aim at.

## Settings

Hold Select and press Start, or press F2. Move with the D-pad or the arrow keys. X or Enter opens a
category or changes a setting, left and right change it too, and Circle or Escape goes back. Changes
take effect at once and are saved.

- **Speech**, in three parts:
  - General: turn conversations or subtitles off, and choose PlayStation or Xbox button names.
  - Battle: whether your skills and items are read every time you open them or once per battle, and damage numbers
    hit by hit, added up, or each one the moment it appears.
  - Navigation: turn off any of these: the distance left while guiding, route search updates, the new direction when
    the game turns the camera, walking and running, Esquie and camp prompts, names of flags you come near, what interaction
    prompts are for, and who you switch to. What to do on the way, such as a jump, is always said.
- **Controller:** which button is the mod button, and how long to hold it.
- **Navigation:** whether autowalk does jumps and climbs itself, the ledge guard, whether guide
  gives directions by speech, sound or both, how far the scanner lists things (25 to 150 metres), directions by camera or by compass, help on climbing walls, and which
  explore sounds you hear.
- **Assists**, all off at first:
  - Wider dodge and parry windows, as on Story difficulty.
  - A sound shortly before a hit lands, with a setting for how early it comes.
  - Longer strike reach, for starting battles with the first turn.
  - A ping from an enemy you could strike.
  - Enemies that don't wander.
  - Enemies that notice you less easily, or not at all.
  - With guide on, a jump or climb done for you: stand still within 3 metres of one guide names, and hold your jump
    button or key. Tap it to jump yourself.
  - On the world map, travel straight to an entrance you've already been to. You arrive outside it.
  - Autoaim for shots, in battle and outside it: the camera turns to the target you've picked, or the nearest. You still shoot,
    and moving the camera takes over.
- **Controller commands** and **Keyboard commands:** change any command. On the keyboard, Control, Alt and
  Shift can be part of it, and with them the arrows.
- **Sound glossary and volumes:** plays each of the mod's sounds by name. Left and right make that one quieter or louder, from
  off to 200 percent. The first entry is the volume for all of them; the sounds
  come after it in groups, such as Explore or Battle and aiming.
- **Updates:** turn the check at the start off, or check now.
- **Help:** says all the commands.

The settings are kept in `paintedaccess.ini` in the `paintedaccess` folder. Delete that file to get
the defaults back.

## Changing the sounds

The mod's sounds are files in `Sandfall\Binaries\Win64\paintedaccess\sounds` in the game folder.
Swap any of them for your own sound with the same name, then restart the game. WAV, FLAC, MP3, M4A,
AAC and WMA work, and `readme.txt` in that folder says what each sound is for.

The installer and updates keep the sounds you changed, and replace the others when there's a better
one. To get a default sound back, delete your file. **If you update from the zip instead**, keep a
copy of your sounds: unzipping over them replaces them.

## What to expect

- Some screens and features were built from the game's data and haven't been met in play yet.
- Routes sometimes fail or stop short, above all where there's a lot of climbing. If one does, a
  [bug report](https://github.com/Shadowcat42/painted-access/issues) with the log helps a lot.
- Without a [ready-made map](#ready-made-maps), the scanner takes a while to work out what you can walk to: often half a minute, and up to a few minutes in big
  areas. It starts again when you've moved on. Until it's done, the order is partly a guess, and something you can't
  get to may not say "no way found" yet. In a new place, standing still for a bit helps. You can use the scanner meanwhile.
- The sound shortly before a hit (an assist) doesn't know every attack, so silence doesn't mean
  you're safe.
- Many of the mod's sounds are placeholders. You can [use your own](#changing-the-sounds).

## Updating

When the game starts, Painted Access asks GitHub whether a newer version is out. If one is, a
window opens before the game does, with what's changed in a text box you can read line by line,
and three buttons: Update and restart, Skip this version, and Not now. Update downloads the new
installer, checks it against the release's checksums, closes the game, installs the update
(Windows asks for administrator rights), and starts the game again.

The check sends an ordinary request for the list of releases, and nothing about you or your game.
To turn it off, use the Updates category of the mod's settings menu, or set `check = false` under
`[updates]` in `paintedaccess.ini`. Check for updates now, in the same category, looks while you
play; if there's a newer version, the window opens the next time you start the game, even if you
skipped that version or turned the check off.

The check at the start holds the game for at most about 5 seconds (30 after Check for updates now).

## Ready-made maps

With a map of the level, guide and autowalk find routes much faster. The installer offers to download the maps (about
120 MB), and if you haven't been asked, the mod asks once when the game starts. If you say no, it asks again
only after an update.

You can wait for the maps before the game starts, in a window with a progress bar, or download them while you play. If you
play right away, each map works as soon as it has arrived, also for the area you're in. The mod says when they're all there.

You can also start it yourself: Download ready-made maps, in the Updates category of the mod's settings menu.
That entry also says how far a download is.

After that, the mod fetches only the maps that are new or changed, when the game starts and the update check is on.
Everything works without the maps too, only slower. The maps come from this project's GitHub page, and like the update check,
asking for them sends nothing about you or your game.

## Uninstalling

Run the installer again and choose Uninstall. It asks whether to delete your settings, marks,
log and changed sounds too. The ready-made maps are removed either way. By hand: delete `version.dll` and the `paintedaccess` folder from
`Sandfall\Binaries\Win64\`. The folder holds your settings and sounds, so copy out any you want to
keep. The installer never replaces a `version.dll` from another mod without asking, nor removes it.

## Reporting a problem

[Open an issue](https://github.com/Shadowcat42/painted-access/issues/new/choose) and attach
`paintedaccess.log` from `Sandfall\Binaries\Win64\paintedaccess` in the game folder. The log starts over each
time the game starts, so copy it before you play again. It holds everything the mod said, the
buttons you pressed and the folder the game is in, and nothing is sent anywhere unless you send it.

## For developers

The mod is a single DLL named `version.dll` next to the game exe. Windows loads it with the game,
and it passes every real `version.dll` call through to the system copy. It doesn't need UE4SS.
[CONTRIBUTING.md](CONTRIBUTING.md) says how to build it and where things are.

**Spoilers:** the source, `docs/` and the older entries in [CHANGES.md](CHANGES.md) name characters,
places and enemies from the whole game.

## Credits

Painted Access is made by [Shadowcat42](https://github.com/Shadowcat42), with much of the code
written with the help of Claude, Anthropic's AI.

It's built with:

- [Prism](https://github.com/ethindp/prism) by ethindp, which speaks through your screen reader.
- [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu, which connects the mod to the
  game.
- [doctest](https://github.com/doctest/doctest), for the tests, and
  [Inno Setup](https://jrsoftware.org/isinfo.php), for the installer.
- [Dumper-7](https://github.com/Encryqed/Dumper-7), [UE4SS](https://github.com/UE4SS-RE/RE-UE4SS) and
  [CUE4Parse](https://github.com/FabianFG/CUE4Parse), for finding out how the game works. They aren't
  part of the mod.

Ideas and examples came from:

- [Say the Spire 2](https://github.com/bradjrenshaw/say-the-spire2) by bradjrenshaw: the way battles and menu pages are reviewed.
- The Last of Us Part II: the navigation assistance and the ledge guard.
- [grimdark](https://github.com/ahicks92/grimdark) by ahicks92 and
  [darkvision-wotr](https://github.com/bradjrenshaw/darkvision-wotr) by bradjrenshaw: how an
  accessibility mod can be put together.

Clair Obscur: Expedition 33 is by Sandfall Interactive, published by Kepler Interactive.

## License

Painted Access is free software under the [GNU General Public License, version 3](https://github.com/Shadowcat42/painted-access/blob/main/LICENSE), with
[an additional permission](https://github.com/Shadowcat42/painted-access/blob/main/LICENSE-EXCEPTION.md) to combine it with the game. You may use, change
and share it; if you share your own version, share its source under the same license too.

The source is at https://github.com/Shadowcat42/painted-access. Bundled libraries keep their own
licenses: [Prism](https://github.com/ethindp/prism) (MPL-2.0) and
[MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause). Painted Access is a fan project,
not made or endorsed by the game's developer or publisher.
