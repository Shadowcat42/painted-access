# Changes

Player-facing changes, newest first.

## Unreleased

- New setting: Scanner range, in Navigation, from 25 to 150 metres. It was always 150, and stays so when you update. New
  installs start at 100. Marks, flags you've used, what you've hidden and the world map's known entrances are still listed from any distance.
- Fixed: flags you've used could be missing from the scanner's list of them until you came near them again, after loading a game or entering a level.
  The mod now remembers where they are, once it has been near each one with this version.
- Exits you've seen in a level, or heard from the scanner, stay in Exits at any distance, also on later visits.
- The scanner's Places category is now called Flags, and lists only the flags you've used. Exits and marks have categories of their own.
- Where a level has more than one exit, they no longer all just say "Exit". They're "Entrance" and "Exit", or have a number
  where the game doesn't tell.
- Explore sounds keep playing while guide or autowalk is on, so you hear what you pass on the way.
- New sound while guide is on: waypoint reached, three quick notes, when you're round a turn or have finished a jump, climb, drop
  or other move on the route.
- The sound glossary is now a mixer too. Left and right change how loud a sound is, from off to 200 percent, and play it. The
  volume for all sounds has moved there from Navigation.
- Two beeps when a cutscene starts, high then low, and two the other way when you have control again. Conversations, flags and
  menus don't play them. You can turn them off in Verbosity.
- Looking round ground the mod has already mapped is much quicker, so the scanner's order settles sooner as you walk about. New
  ground is a little quicker too.
- Autowalk gets stuck less: it jumps when it's up against the ledge it should climb, gets itself out when wedged between rocks,
  takes a proper run-up on small pillars, and tries another ledge when one won't be climbed.
- Autowalk no longer takes far longer to find a route when the game has just dropped to its walking pace, as after a flag or a
  battle. It also stops giving up right after it has found another way, and looks for another way when it can't line up a sprint jump.
- Fixed: routes could lead down through a crack too narrow to fall through.
- Fixed: ground under several layers of rock or roof was sometimes never found, so a room or a chest down there couldn't be
  reached. Routes also step down off rubble they can stand on, and use ropes from a little further off. In one early
  area that opens the way from the first half to the second.
- Some things you have to shoot for a side quest were missing from the scanner, because the game builds them like its crates and
  barrels. They're listed under objects now, with "in sight" when you could hit one from where you stand. You can guide or
  autowalk to them, and explore sounds ping them. Ones you've emptied are left out.
- Fixed: autowalk could give up at the very moment it had found another way. It also tries a jump over a low step the second time
  it gets stuck, not only the first.
- Fixed: guide or autowalk to something with "no way found" could say so again without the wider look it had just begun. On a
  ready-made map the scanner also no longer says "no way found" when the way there only makes a long detour.
- The scanner no longer lists two chests before the game has brought them out. Until then they wait where you can't get to them.
- The dodge and parry cue now covers attacks that hit through projectiles, flying slashes and the like. That's 29 more attacks with
  cues, and more of the hits in 13 others. Most of these times come from the game's files and haven't been tried in a fight yet.
- Fixed: the cue came more than a second late in two of a boss's attacks.
- Fixed: the dodge and parry cue no longer plays when a Greatsword Cultist cuts themself to cover their sword in blood. That
  damage is theirs, not yours.
- The sounds for attacks that can only be parried or only be dodged are gone, also from the sound glossary. The game has no such
  attacks, so they never played.

## 0.2.0 (2026-12-29)

This release is mostly about playing on the keyboard. It also adds autoaim, reads the game's rebinding pages and setting
descriptions, and makes narrow beams and spinning wheels easier.

### Keyboard

Blame the mod developer for not doing this before. He forgot, because he's primarily a controller boy.

- Autowalk works on the keyboard with no controller connected. Before, it said it was walking and stood still. Pressing one of your
  movement keys cancels it, as pushing the stick does.
- New default keys. Period and comma step through items, right and left bracket through categories. Slash says where the selected
  item is, Shift+Slash guides you to it and Ctrl+Slash walks you there. Ctrl with the arrows moves through the review
  lists. In battle, H is HP, M is AP and G is the character's gauge. Alt+A and Alt+D turn the camera to the next compass point,
  and the key left of 1 repeats the last line. If you're updating, you keep the keys you have; to get these, delete the
  [keyboard_commands] part of `paintedaccess.ini`.
- The review lists work on the keyboard. Their keys, and the ones for HP, AP, the character gauge, what a page spends, and
  descriptions, did nothing before: each was shared with a command for exploring, and only that one got the press.
- The mod's keyboard commands can use Control, Alt and Shift with a key, arrows included: Control Up Arrow, say. Set them in the
  mod's settings, Keyboard commands. The game doesn't get the key of such a combination, but it does get Control, Alt or
  Shift themselves, so check what you have on those.
- The ledge guard holds back your movement keys at a drop, as it does the stick: keep holding for two seconds to go over, or press
  another direction to walk along the edge.
- The mod says "Walking" and "Running" when the game switches between them. Its Toggle Walk is on Left Control (and L1) by
  default. You might want to move it.
- NVDA's own commands work while the mod's settings are open. The mod took every key there, Caps Lock and Insert included.
- If you have the jump assist on, holding your jump key does the jump or climb that guide names. A tap is still your own jump.

### Buttons and settings

- The game's rebinding pages (settings, Controls) are read. After Edit Bindings, each row says its action, its button and its
  place in the list. Confirm on one says "Press a button", then what it was set to and which actions lost theirs: "R1. Strike is
  now None". The review lists have every binding.
- Guide, autowalk, the jump assist and spoken prompts follow the buttons or keys you've set for jump, run, interact and the rest.
  They only knew the game's own. Autowalk says so if one is on something it can't press.
- Settings rows are followed by the game's description of the setting, or why it's locked. Changing a value says only the
  value. The review lists have the description line by line.
- "Press Any Button" is read when the game starts.

### Autoaim and what's spoken

- New assist, off at first: Autoaim for shots. When you aim, the camera turns to the target and stays on it: the enemy, body
  part or thing you've picked, else the nearest to where you're aiming. You still shoot yourself, and moving the camera takes over.
  Outside battle you hear what it settled on, such as "Barrel, 12 metres".
- Aiming outside battle, a big target stays in the list as long as any part of it can be hit.
- New settings category, Verbosity. "Read skills and items every time you open them" reads the whole list each time in battle;
  without it, that's once per battle and when something changes. Off at first.
- Interaction prompts say what they're for: "Square, Interact, Expedition flag". You can turn that off in Verbosity.

### Getting around

- Spinning wheels with posts round the rim, as on Gestral Beach's Wipeout: autowalk goes out between the posts, and times and
  steers its jumps to land between them. Wipeout can now be finished with autowalk, though it may take a few tries.
- On a spinning wheel, guide's beacon stays on the next place to go, so it goes round you as you turn.
- Guide's beacon is lower when it's behind you, like explore's pings. Before, behind sounded the same as ahead. Its pitch changes
  less for height than it did. While flying it's as before.
- On a narrow beam, the ledge guard keeps you from drifting off the side, and you go on along the beam. It warned only as you fell.
- The ledge guard holds you back at a sprint jump guide names if you aren't sprinting: from a run it can't be made.
- Autowalk and guide no longer cut the corner where two narrow beams meet.
- Autowalk lines up with a running jump before it takes off, if the way there comes in at an angle.
- After a long fall the character rolls on several metres. Routes now jump where there's floor to roll on, when they can.
- Autowalk no longer drops to walking pace after a sprint, or changes its route in the middle of a jump or a run-up.

## 0.1.0 (2026-12-28)

Initial public release.

## Before the first release

What changed during development, newest first. **Spoilers:** it names characters, places and enemies.
Some of it was changed again later, so older entries may no longer be true.

- Autowalk and the jump assist no longer sprint right over a small landing nearby, such as the pillars to a chest in Stone
  Wave Cliffs. They take a shorter run-up, steer in the air to come down on the middle, and never back up over an edge.
  Guide says the shorter run-up too. The pillar jumps work in the game.
- From the last of those pillars the way goes straight across to the chest's rock, instead of down to a ledge and up two
  climbs. Running jumps no longer leave too fast, and before a climb that's too high from where you stand, autowalk and the
  jump assist first go to where it can be reached. Not tried in the game yet.
- Grapple points: the game ignores Square unless the point is on screen. Autowalk turns the camera to it first, and when
  you press it yourself you hear "Grapple point not in view. Turn the camera to it." Not tried in the game yet.
- Enemies summoned during a battle are in the review lists, and can be picked in free aim. Only those there from the start
  were. Not tried in the game yet.
- Guide and autowalk find very long ways round, such as the one to the chests by the airship in Stone Wave Cliffs: over
  400 metres, for a chest 90 metres off. The quick look for a way stopped about 100 metres out. It also goes through low
  crawls now. Not tried in the game yet.
- A rope still rolled up at its top is listed by the end it can be let down from, as "Rope, top, not let down yet". Guide
  led to the ground under it, where there's nothing to use. Not tried in the game yet.
- The game menu's first page says who is in your party: "Gustave, in party, Level 32", or "not in party". Adding or
  removing someone is said, with how many are in ("added to party, 3 of 3"), and so is why it won't let you, such as
  "Party full". The review lists there have everyone in one place, under "Party". In the character menu, switching to
  someone outside the party says so. Not tried in the game yet.
- What the mod says is also shown in braille, with NVDA, JAWS and the other screen readers whose braille Prism supports.
  Not tried on a braille display yet.
- DualSense and DualShock 4 controllers work with the mod without Steam Input too. The game reads them in a way of its own,
  which the mod didn't see: no mod button, no moving in the mod's settings. Create is Select, and so is a click of the
  touchpad, which is what the game itself uses there; a quick tap of either pauses. Not tried in the game yet.
- With more than one controller connected, the one you're using counts, and the game sees the others at rest. Not tried in
  the game yet.
- Battles: gradient charges are read. Each party member's list has a line for them after AP ("Gradient charges 1 of 3,
  next 40 percent"), and the AP button says them after the AP. The gauge is shared by the whole party. "Gradient charge
  gained, 2 of 3" is said when one is gained. A gradient attack's cost is now said in charges, in battle and on the skill tree; it was said as AP. Not tried in the game yet.
- World map: Stone Wave Cliffs' objective is the entrance you can walk to, not the exit across the water, where the game's
  own marker is. The far end of a level is called its exit. Not tried in the game yet.
- Routes no longer run over ground buried under a low rock, where autowalk pushed at the rock and stopped. Not tried in
  the game yet.
- Guide and autowalk no longer stop just out of a grapple point's reach when there's a closer place to stand. Not tried in
  the game yet.
- Guide and autowalk set off sooner on new ground: they look over it in big steps first, then closely at the stretch
  ahead, and go on looking for a shorter way while you walk. The scanner uses the same quick look to say sooner what can
  be reached.
- The mod says its version when it loads: "Painted Access 0.1 loaded."
- Where the game holds the camera still, as in Lost Woods, directions are always the stick's ("ahead", "left"), also with
  compass directions on, and trying to turn says "Fixed camera". Not tried in the game yet.
- Outfits and haircuts are described too, the standard ones included: with one focused in the wardrobe or a shop, hold
  Select and press Square, or press Home. Not tried in the game yet.
- Guide and autowalk can take drops of more than 30 metres where falling does no harm, also where the edge is too steep to
  stand on. That finds the way to the Chromatic Orphelins in Yellow Harvest.
- A new assist, off at first: on the world map, travel straight to an entrance you've already been to. Select it, then hold
  Select and hold D-pad right, or press B, twice. You arrive outside it.
- World map: a place you can't get to says why when it's rough ground or water: "past rough ground", "across water". "No
  way found" is left for the rest. The scanner and guide both say it. Explore's wall sound is different for rough ground
  and for water; both are in the sound glossary. Riding Esquie, rough ground no longer sounds as a wall. The rough
  ground sound has been tried in the game, the rest not yet.
- Guide checks that you can walk straight to where it points, so walls and corners shouldn't be in the way. It keeps up
  with where you are when the target is far off, and a corner counts as passed once the way on is clear, so you no longer
  have to hit the exact spot. Not tried in the game yet.
- Guide says again what to do at a jump, climb, drop or high step while you're still there. It said it once.
- Guide says how far you fall when the ledge below is so short that walking off at the usual pace carries you past it:
  "drop down, about 2 metres to a ledge, 7 if you miss it". It only gave the first drop.
- In big levels, guide no longer loses a full route to a far target and leads you to a dead end, and finds its way again much
  sooner. Auto-walk notices when it's stuck on the way there: it used to stand still without a word.
- Guide and auto-walk wait during a battle and look for the way again after it. They used to go on searching from the
  battle's arena, and could point you back to it afterwards. If you were on your way to the enemies you beat, they stop.
- Battles: with the dodge and parry cue off, the jump sound now plays when the game warns of an attack you must jump, usually
  about a second before it lands. With it on, it still plays at the moment to press. Not tried in the game yet.
- Battles: when an enemy absorbs a hit and is healed by it, "Absorbed" is now said as the hit lands, and each one is in the
  damage log. Only the amount healed was said before, seconds later. Not tried in the game yet.
- Dodge and parry cue: every hit of the Glaise's earthquakes now has it, where only the first did. So do missing hits of 13
  other attacks, among them Lancelier, Braseleur and Duelliste ones. Not tried in the game yet.
- Dodge and parry cue: the Potier's pots now have it for each shot, but not for a pot you've shot off. So does the wave the
  Braseleur sends along the ground, which you jump. Not tried in the game yet.
- Riding Esquie, guide finds its way much faster, and no longer starts its search over because you moved or asked again.
  The ground he and you have been over is remembered when you get on and off.
- Free aim in battle: a target with something in front of it, such as a raised shield, is read as covered, and you're told
  when that changes while you aim at it. When only part of it is hidden, the tone leads to the part that shows. Not tried in
  the game yet.
- After a fall, guide and auto-walk look much further off for the way back up, such as a climbing wall and a grapple point
  passed earlier, where they used to lead to the spot below the target. In a very large area this can take a minute or
  more; they say when they find it.
- Guide, autowalk and the jump help no longer count a ledge about a metre high as climbed while you're still under it.
  Esquie in his nest can be found: routes lead to the platform you talk to him from, not 30 metres below it. Not tried
  in the game yet.
- The scanner counts height for things it doesn't know the way to yet, so on a roof, people in the street below no longer
  come before what's up there with you.
- The Lampmaster's Lamp Trial: each lamp is named as it flashes ("left lamp 2"), by the same name it has in the free aim
  list, so you can shoot them in that order. The loose lamps in the first phase leave the list while they're off. The
  trial works in the game.
- Free aim: separate targets, such as the Cruler's weak spots, are no longer listed twice. When the target you chose is
  used up, the aim goes back to the enemy itself and stays there. Not tried in the game yet.
- Foretell on an enemy is read with how much of it there is ("Foretell 5"), as its icon shows, and Sciel's own gauge is
  now called Charges ("Charges, Sun 1") instead of Foretell. A status whose number keeps changing during a skill is
  read once it settles. Not tried in the game yet.
- No more freeze of a quarter to over half a second about once a minute. The mod was looking through everything the game
  had loaded for ropes, ladders and the like that the level doesn't have. Not tried in the game yet.
- Pictos and Lumina lists: up and down now stay in the column you're in and stop at its ends, as on the skills page,
  instead of going round to the other end. Before, a last row that wasn't full moved you to another column. Going left
  from an equipped slot also takes you back to the Picto you were on, instead of a different one for each slot. Not tried
  in the game yet.
- You can hide a person, object or exit you're done with: select it in the scanner, then hold Select and hold X for half a
  second, or press Delete. It leaves the
  other categories and the explore sounds, and goes in a new last category, Hidden, which lists everything hidden in this
  level from anywhere. Do the same again to unhide it. Only that one is hidden, not others with the same name.
  Not tried in the game yet.
- Any mod command can go on a held button: in the settings, under Controller commands, hold the button for half a second
  instead of pressing it. The same button pressed keeps its own command, which then comes as you let go. Not tried in the
  game yet.
- The scanner calls more people what the subtitles call them: "Gestral Gambler" where it said "Gestral", "Gestral Worker"
  where it said "Gestral Chad Main".
- People who share a name have a number, like "Gestral 3". It stays the same wherever you go and whenever you play. Where the
  game numbers some itself, like "Gestral Kid 1", the mod says "Gestral Kid, number 2" for the others.
- After the game moves you somewhere, like into the arena in Gestral Village, the scanner lists what's near you there first.
  It went on putting what was near the old place first, for minutes. Not tried in the game yet.
- Guide and autowalk find their way to people you talk to across a table, like Limonsol at the arena in Gestral Village,
  and to very wide ones. They looked for a spot closer than you can get, and found no way. Not tried in the game yet.
- The scanner learns up to twice as fast what you can walk to. Not tried in the game yet.
- When crates or barrels shut the only way somewhere, guide and autowalk say so, take you up to the first one in the way
  and say where it is. Smash it and guide goes on, to the next one if there is one. Before, they only said they couldn't
  find a way. The first try reached the chest, but slowly, so these are changed since and not tried yet: at the crate,
  guide points at it instead of at the chest far behind you; after each one the next way comes much sooner; and autowalk
  no longer gives up at a corner too close to a wall.
- People the game gives no conversation, like some of the gestrals in their village, no longer ping when exploring, and
  the scanner leaves them out. If the story gives one something to say later, they show up then. Not tried in the game yet.
- Fixed the game freezing for good shortly after arriving in Gestral Village.
- Autowalk and the jump assist steer more exactly. The game ignores small sideways pushes of the stick, so they went the
  way the camera faced instead of making small corrections, and slid off narrow beams. They now allow for that, keep to
  the middle of narrow ground, and jump a little earlier where the edge curves away. Not tried in the game yet.
- Gestral Beach's climb: while you're on the wall, each falling boulder has a tone from the side of its lane, yours in
  the middle and loudest. The tone drops in pitch until the boulder reaches you, then a thump says it's past. Silence
  means nothing is falling above you there. The mod also says when one knocks you off. Not tried in the game yet.
- Beach volleyball on Gestral Beach can be played by ear. Not tried in the game yet.
  - Each ball has a sound as it's sent, from the side it will land on, and fireballs have their own. Then four beats,
    the last as the ball comes into reach. A beat rings when you stand where a strike straight ahead can hit it. If it
    comes from the middle but doesn't ring, move forward.
  - Strike on about the third beat, with the stick pushed towards the enemy: otherwise you strike the way you're facing.
  - The countdown is read, and both rafts' health is said at the start and when it changes.
  - The strike range ping assist also pings when it's time to strike a ball, and turns you to it.
- The race on Gestral Beach has routes from start to finish, by guide or autowalk. Not tried in the game yet.
  - The countdown is spoken, and as each medal's time goes by the mod says so. Where am I gives your time first.
  - "Finish line" is in the scanner, also from beside the Gestral who starts the race. Guide and autowalk can be
    started during the countdown; autowalk sets off at "Go!".
  - Autowalk sprints wherever there's room, and guide names each move earlier the faster you go. Only in a race.
  - The course is mapped while you're on the beach, so the route is ready when the clock starts. That probably takes a
    minute or so after you arrive.
  - Falling in the water cancels the race, and the mod says that too.
  - A climbing wall you get on in the middle, with a top on each side, is part of routes now.
- The tower climb on Gestral Beach has a route from bottom to top, by guide or autowalk. Not tried in the game yet.
  - A fall of 5 metres or more says how far you fell, anywhere in the game, unless guide had just named the drop.
  - When there's no other way, routes also use short landings with a wall behind them and narrow or awkward ledges.
  - The ledge guard gives its "sends you back" warning only for drops that do, not for every drop over 21 metres.
  - Being sent back to the start is noticed even when you fell close to it.
- Riding Esquie: guide plans for his size and the ground he can cross, and makes a new route when you get on or
  off. On foot, it says when rough ground or water is what stops the way. The prompt for summoning him and getting
  off is read. Autowalk isn't available while riding. Not tried in the game yet.
- Swimming and flying with Esquie: guide routes over water once it's unlocked. In the air it points straight at the
  target with the distance and how far above or below it is, says how far to go up (or which way round) when something
  is in the way, and makes a route when you land. The take-off and
  landing prompt is read, "Where am I" gives your height, and the ledge guard is off in the air. Not tried yet.
- World map: four back exits that the game's map leaves out are named once you've visited the place they lead
  to, instead of "Unknown entrance".
- The Wipeout course on Gestral Beach has routes from start to finish, by guide or autowalk. Not tried in the
  game yet.
  - A balance tone on narrow ground such as beams: silent in the middle, then on the side you drift to, higher
    and louder towards the edge. It works anywhere narrow, with or without guide.
  - Spinning wheels say which way they turn when you step on, and guide's beacon allows for being carried round.
  - A moving platform has a sound when it comes within a jump and another when it leaves.
  - After a fall that puts you back at the start, the mod says so, and guide or autowalk starts again from there.
  - Routes take a jump that only just catches the far edge, when there's no other way.
  - What lies past such a jump is no longer called "no way".
  - Autowalk lets go of the stick once past a landing that goes straight on. Before, it turned the character round in
    the air, and the game's landing roll took them off the side of the beam. Its running jumps also keep to their line.
  - The moving platform is read (it wasn't, so no route went past it).
- New assist, off at first: with guide on, stand still at a jump or climb it names and hold X, and that one
  move is done for you: the run-up, the jump, the steering and the grab. Then you have control again. A tap
  is your own jump, as before.
- Autowalk waits until the game takes a jump: straight after a climb its press did nothing, and it sometimes
  walked off the edge. Sprint jumps are pressed a little earlier when the game runs at a low frame rate.
  From standing, it now backs up for a running jump.
- Routes grab a ledge that a jump falls just short of. In the Ancient Sanctuary, every route to the caged
  chest ended right under it.
- Weapon descriptions: with a weapon focused, hold Select and press Square, or press Home, to hear what it
  looks like. Works in the weapons list, on the character page, in shops and at the Curator.
- Where am I (hold Select and press D-pad left, or N): the level, the nearest expedition flag you've used
  by the name of its area, and the ways on you can see from here: "Ways on: ahead, wide; left, narrow,
  going up; behind, where you came from". If you already had a command on that button, it stays, and you
  can choose another button for this one in the settings.
- Explore sounds: reaching a fork plays a sound towards each way on, one after another. It has its own
  switch, and is in the sound glossary.
- Expedition flags you've used are named by their area, "Sanctuary Maze, expedition flag"; others say
  "not used yet". "Near Sanctuary Maze" is said when another flag becomes the nearest.
- The scanner has a Places category: flags you've used, exits you've seen, and your marks.
- Pictos and skills pages: moving between panels says which one you're in, "Equipped Pictos", "All
  Pictos" or "Luminas", "Equipped skills" or "All skills". While equipping, the mod says what to choose
  next ("Choose a slot for Burning Mark", "Choose a Picto for slot 3"), then "equipped" once it's done, or
  just the panel's name if you cancelled. Unequipping says "unequipped".
- The Pictos list says who has each one equipped, the skills list says which skills are equipped, and
  skill slots say their position. Equipping no longer repeats the character's name over the item.
- A new weapon's pop-up says who it's for. New Pictos and weapons label their numbers ("Level 4",
  "Lumina cost 5"), and a weapon's element is named.
- Pétanks, the Nevrons that run away from you: guide and autowalk now drive one to its glowing base, by
  leading you round to the side it should run from, then at it. Once it's on its base, walk into it to
  fight. The scanner names it and its base by colour. The enemy awareness assist leaves Pétanks alone,
  since one that doesn't notice you can't be fought. Driving one all the way with guide or autowalk hasn't been tried yet.
- Explore sounds: everything in sight now pings together, every 0.6 seconds, instead of one thing at a
  time, so you can follow one as you move. Several of a kind come just after each other, at slightly
  different pitches when they're close together. "Explore: pings" in the settings, under Navigation,
  switches back to one at a time.
- Explore sounds now include enemies in sight within 20 metres, with the strike sound. The strike range
  ping is now quicker, so an enemy within reach pings twice as fast as one that's only in sight. There's a switch for it
  under Navigation in the settings.
- Chasing a Pétank without guide or autowalk: with explore sounds on, it and its base each have their own
  sound while in sight, up to 50 metres away. The Pétank's gets quicker while it runs, and you're told
  when it's on its base.
- New command in menus: hold Select and press X, or backslash, to hear how much you have of what you
  can spend there: Chroma in a shop, skill or attribute points, Lumina points, Chroma Elixirs at a flag,
  and at the Curator the catalysts, Colours of Lumina or tint materials.
- In battle, hold Select and press X for the current character's HP, Square for their AP, and Triangle
  for their own gauge, which used to be on X. On an enemy's turn, each says the whole party's. On the
  keyboard: backslash, Home and End.
- Guide and explore sounds stop whenever you can't move: at an expedition flag, in the game menu,
  shops, the Curator, journals, conversations, cutscenes and battles. They come back shortly after.
- Exploration commands work only while you're exploring (and on the world map screen). In menus and
  conversations those buttons and keys do nothing, instead of running the scanner or guide behind them.
- F1 works everywhere and says only the commands that work where you are. Help in the settings menu
  still says them all.
- Routes no longer lead through a level's exit to something beyond it, so autowalk doesn't leave the
  level by accident.
- The world map is mapped around you while you stand or walk, so routes there are found sooner. Routes
  to very big enemies are found too.
- Only `version.dll` still lies among the game's files. The rest is in a `paintedaccess` folder next
  to it: settings, marks, log, sounds and the other files.
- The mod's sounds come as files, in `paintedaccess\sounds`. Swap any for your own (WAV, FLAC, MP3,
  M4A, AAC or WMA); the readme there says what each one is for. Installing or updating keeps
  the ones you changed. A missing or broken file plays the mod's own version, as before.
- Choosing a target says the new one at once. It could take seconds, say nothing, or name the wrong
  enemy, because the mod followed the mouse pointer rather than the game's selection.
- Targets are numbered from left to right, the order the D-pad moves through them. With three
  enemies they used to run 3, 1, 2. The enemies in the battle buffers are in the same order.
- Skills that hit everyone say "All enemies" or "All allies" instead of naming one of them.
- Releases come with an installer: one window that finds the game through Steam (or lets you type
  or browse to it), with Install and Uninstall. Uninstall asks whether to keep your settings and marks.
- Updates: when the game starts, Painted Access checks for a newer version. If there is one, a window
  opens before the game with what's changed, readable line by line, and Update and restart, Skip this
  version, and Not now. Update installs it and starts the game again. Turn the check off in the
  settings menu's new Updates category, or with `[updates] check` in the ini. Check for updates now,
  in the same category, looks during play and says whether there's a newer version; the window then
  comes up the next time you start the game.
- With Read conversations or Read subtitles off, repeat last line (hold Select and press Circle,
  or F3) still says the last line you missed, if nothing else was said since.
- Guide and autowalk find ways that go out past the target and come back, such as a grapple point
  beyond an enemy down in a pit. They used to lead to a dead end.
- Buttons on this screen: hold Select and press D-pad down, or press F7, to hear every button the
  game shows on the screen and what it does: "hold X, Buy Item. hold Square, Fight Merchant. Circle,
  Back". It says when a button has to be held, and when it's unavailable. It's also the last buffer
  on the menu pages.
- The Curator, upgrading weapons: each weapon says which Chroma Catalyst it needs, how many, and how
  many you have. Picking one says what the upgrade changes, such as "Level 2 to 3, Power 83 to 110",
  and that X has to be held. After an upgrade you hear the next one.
- The Curator, expedition resources: how much Colour of Lumina you have, each character's Lumina
  Points, what each tint needs and how many you have, and what changed after an upgrade. This screen
  now has buffers.
- Shops: your Chroma is said as the shop opens and after you buy something. Items read their price,
  stock, how many you own, and why you can't buy them, followed by their description.
- Shops have buffers: the focused item, your Chroma, and the buttons.
- Choosing who fights the merchant: the characters read with their health and level.
- The game menu's first page has a buffer with your Chroma.
- In battle, skills that take their element from the weapon no longer read empty brackets: "Low
  Physical damage." The menus say "Uses weapon's element.", as before.
- Maelle's skills say which stance they switch to: "Offensive Switch, 1 AP, switches to Offensive
  Stance". The game shows it only as an icon. The same icons on other skills are read too: Verso's
  ranks, Sciel's Sun, Moon and Twilight, Monoco's mask wheel steps, and Break.
- Skill wheels name the right button for switching column, the one the game shows: "R2 switches
  column" in the first, "L2 switches column" in the second. It used to say "R2 and R2" or "R and R".
- Doors: the scanner says "Door" and whether it's open or closed. Pressing interact on a door that
  only opens from the other side says "locked from this side", and the scanner remembers it.
- Gates and doors that a switch opens are listed too, and say so when they open or close within
  30 metres. The manor's switches are called what they look like, with "used" once used.
- Routes look again when a door or gate has moved. A route that gives out beside a closed door names
  the door.
- The scanner lists what you can walk to first, nearest by the way there. After that comes what it
  doesn't know yet, then what's "behind a closed door" or has "no way found". Nothing is left out.
  A category says how many things are within reach.
- The scanner notices when something that was in the way is gone: a wall the story removes, a painted
  boulder you broke. It used to keep saying "no way found" for the manor's exit after the Curator.
- The scanner sorts by the way from where you stand now, and says when it's much longer than it looks:
  "Chest, 12 metres, north, about 60 metres to walk". The survey starts again every 5 metres you
  move; until it has been somewhere, that place sorts by straight distance and says nothing about
  the walk. In big levels such as Flying Waters, places close by that it can't reach now say "no way
  found" instead of sorting after everything else.
- Routes jump across a gap and climb straight onto a ledge higher than a jump, where the game lets
  you climb it: "jump across and climb the ledge, X, stick towards it". Flying Waters' second
  climbing wall is one.
- Routes take long drops: falling doesn't send you back anywhere in the levels so far. A grapple
  island in Flying Waters said "no way found" for everything because of it.
- Grapple points are used from as far as the game offers them.
- Routes find long sprint jumps down onto lower ledges, and judge jumps by the real edges rather than
  roughly. The Intact Mine's column course in Flying Waters is one: routes used to stop under the chest.
- Running jumps go by the run-up there's room for, as the game speeds the character up, so routes now
  sprint-jump from small tops such as columns. Autowalk backs up as far as the jump needs first; guide
  says "back up 1 metre, then sprint jump".
- The ledge guard no longer holds you back at the take-off of a jump guide is giving, heading for its
  landing.
- Autowalk lines up straight for a run-up, doesn't run faster than a jump needs, and slows down on
  landing, so it no longer sails past small columns.
- Autowalk starts climbing walls only once the game offers the climb, walking closer until it does;
  it used to press too early and give up.
- Guide and autowalk say what's in the way before setting off: "no way found, it's 3 metres below.
  Again to try anyway." They check the ground again before saying it.
- Theoretical, not tried in the game yet: routes use elevators, hot-air balloons, locomotives and
  Sirène's jellyfish. Autowalk gets on, starts the ride and carries on from where it ends; guide says
  when to press the button. The scanner lists each by name.
- Theoretical too: the siege towers' doors are listed, open or closed, and routes go through once one
  has opened.
- Routes go through doors from the side they open from. Autowalk opens them; guide says to.
- Anywhere you've walked counts as walkable from then on.
- The manor: rooms are named when you come in, and things in them say which room once you've been there.
- You've arrived when the game offers to interact with the target.
- Low passages are measured for the crouched body more exactly.
- Paint cages: the scanner lists the cage with how many locks it has left, marks the chest inside
  "in paint cage", and lists the locks as "Cage lock", with "in sight" when you could hit it from
  where you stand. Breaking one says how many are left, then "Paint cage open".
- Free aim in the world finds cage locks. Before, it aimed several metres beside them.
- Swimming manta rays are no longer in the scanner.
- The scanner lists anything the game lets you interact with, even kinds it hasn't met before. Moving
  platforms are new in it. Smashable crates and lamps are left out.
- The scanner leaves out people and things the game has hidden, such as companions who aren't at your
  camp. One entry per group of enemies that fight together, instead of one for each of them. "Chest"
  instead of "Chest Regular", and the camp's fire and gramophone are objects, not people.
- The wider world map (partly tried in play):
  - Level entrances have names: "Spring Meadows entrance". As on the game's map, only the ones
    you've visited, the current objective, and the one you're standing at; others say "Unknown
    entrance". Red smoke means the level is well above yours, blue smoke well below.
  - Under Exits, entrances you know of are listed however far away they are.
  - Walking into an entrance says the level's name, and "Danger!" when the game shows it.
  - The objective command points to the entrance the game marks as your objective, and guide and
    autowalk go to it.
  - Bridges you can activate are in the scanner, with whether they're activated. Once one is,
    routes look again and can cross it.
  - The map screen reads (also untested): opening it says how many places it shows, which way you
    face, and where the objective is. Next and previous item go through the places, nearest first,
    then the map's button prompts. Panning onto a place says it. The place you pick stays selected
    when you close the map, for guide and autowalk. Directions there are compass points.
  - Once camping is unlocked, the mod says "Can camp" and "Can't camp" when that changes, as the
    game's prompt shows it. The button is said the first time.
  - Guide and autowalk no longer count on jumping or climbing there, since you can't.
- Autowalk and guide no longer stop on the floor under a ledge as if they'd got there: they look for
  the way up to it. A search that takes too long goes on while you walk, and says "Full route found"
  if it finds the way.
- Moving the stick cancels autowalk while it's still looking for a way, too. Before, it set off
  anyway once it had found one.
- Autowalk and guide follow tight corners on steps instead of cutting them, which could lead you to
  a part too high to walk up. If autowalk gets held up at a step it tries a jump, and it now notices
  when it keeps slipping back in the same place. Guide tells you when to jump up a step.
- Critical hits are said with their number: "Volester, 35 critical".
- Damage log: a new last entry in the battle review lists (one step back from the first). Every hit
  this battle, newest first, with who did it and the damage type: "Volester hit Gustave, 35
  Physical", "Lune hit Volester, 35 Fire, critical, Weakness!". Damage from a status names the
  status: "Volester, Burn, 12 Fire".
- Damage says how the target takes the element, in the game's own words: "Volester, 35, Weakness!",
  "Resistant", "Nullified", "Absorbed". Hits that are nullified or absorbed used to say nothing.
  In a run of hits on one target it's said once, and again only if it changes.
- The expedition flag's menu reads everything it shows (untested in play so far):
  - Opening it says the flag's number, the zone and the area before the first button.
  - The review buffers hold the party's health; your Chroma Elixirs, the button that heals the
    party when someone is hurt, and your tints; and where you are.
  - Resting or healing says what was refilled.
  - Upgrade Attributes and Learn Skills say "new" while the game shows its star beside them (a
    level gained whose points you haven't looked at).
  - Fast Travel and Challenges read the line above their list. Fast travel points say their
    position, and changing a challenge says its new value.
- The scanner no longer lists enemies you've beaten. Ones that come back after a rest are listed
  again.
- The scanner lists painted boulders, the rocks that block a passage until you can break them with
  free aim (Paint Break).
- When guide or autowalk can't find a full way to something, it goes as close as it can on the
  target's level, instead of somewhere right below it.
- Free aim while exploring: hold Select and press R1 or L1 to step through the things you can
  shoot from where you stand, nearest first ("Lamp, 12 metres, 1 of 3"). The tone then leads to
  that one. Breakable barrels, crates and pots are aimed at their middle.
- Free aim in battle: after picking another enemy, the on-target tick no longer plays for the one
  you were on before.
- Free aim while exploring: the tone now leads to the exact spot the game's shot has to hit (the
  Jar's hammer, not the Jar), and only to targets you can actually shoot from where you stand,
  not ones behind walls or far off.
- New Assists section in the settings menu, for help beyond what a sighted player gets. Every
  assist is off until you turn it on (wider windows, reduced awareness, staying put and the strike's turn are untested in play):
  - Wider dodge and parry windows: as wide as on Story difficulty, whatever difficulty you play.
  - Dodge and parry cue (test version): a sound just before an enemy's hit lands, with its own sound
    for hits you have to jump and the usual gradient sound for gradient attacks. Set how long before
    the hit it comes; 300 milliseconds to start with. It knows 594 attacks; projectiles and some
    others have no cue yet, so silence doesn't mean you're safe.
  - Longer strike reach: your strike in the world reaches twice as far and wide.
  - Strike range ping: a ping (strike.wav) from the nearest enemy you could strike, from its
    direction. Centre it with the camera, or push the stick that way, and strike to start the
    battle with the first turn: your character turns to the enemy.
  - Enemies don't wander: they stay where they are. One that notices you still chases you.
  - Enemy awareness: normal, reduced (enemies see half as far and take twice as long to notice
    you) or none (they never notice you; walking into one or striking it still starts the battle).
- The scanner names people and enemies as the game does: "Jar" and "Lune" rather than "Jar Need
  Light" and "AICompanion Lune", and enemies by their battle names ("2 Lancelier, Portier").
- The scanner says how far up or down something is ("20 metres, north, 18 metres up"), not just
  "above" or "below".
- Skill descriptions (the wheel's cards and the tooltip while targeting) keep the game's line
  breaks, so each condition is its own line instead of running into the next. Condition icons are
  named: "Marked: Applies 2 more Burns", "Rank B: Increased damage", "Offensive Stance: ...".
- Statuses with a number on their icon (Burn, Blight, Barbapapa) say it: "Burn 3", and a change
  in it is announced. Turns left aren't read, since the game doesn't show them.
- An error in one part of the mod now turns off only that part (for example explore sounds), and
  says which. Before, any error stopped menu reading and everything else until the game restarted.
  The log now records exactly where an error happened, so it can be fixed.
- Speech interrupts consistently. Anything that answers what you pressed (menus, sliders,
  attribute points, battle wheels, skills and targets, mod commands) cuts off what was being said,
  even when the game shows it a moment late, and holding a direction keeps cutting off. Things that
  happen by themselves (turns, hits, dialogue, route directions) always wait their turn. Before,
  it depended on how quickly the game reacted.
- Character page: the level, experience and health line is read once when you open the menu and
  again only when it changes (another character, a level gained), not every time you back out of
  Weapon, Pictos or another page. It also no longer cuts off the item you just moved to.
- Guide and autowalk go through low passages where the game crouches you automatically, instead of
  stopping at the entrance. Explore's wall hum no longer hums at those openings.
- Explore mode: grapples ping from the grapple itself, from anywhere you can throw from, and only from the side
  you take off from. Invisible walls no longer hide things from the pings.
- Guide, the ledge guard and explore sounds all go quiet in conversations, cutscenes and battle,
  including the moment a battle starts.

- Attributes: the first point added or removed after moving to an attribute is read out. It was
  silent, and the next press read both.
- In-world dialogue (party lines while exploring) no longer re-reads the earlier lines, under the
  wrong name, when the other character answers.
- In-world dialogue no longer starts with "An advantage.", a sample line the game never shows.
- Works with the current Steam release of the game (Steam build 23765773).
- Lune's stains are counted: two Ice stains say "2 Ice" instead of one "Ice".
- Guide's beacon no longer stays silent at the start of a route until you move the stick.
- The scanner lists expedition flags (under Objects and Everything), so guide and autowalk can
  take you to one. It never did before.
- Explore mode, for finding your own way without guide (off until switched on: hold Select and
  push the right stick down, or press L). A hum from walls close by: ahead, right, left and behind
  each have their own pitch, louder the closer you are, and the hum stops the moment the wall
  beside you ends. Pings from things in sight within 20 metres, panned from where they are and
  lower when behind you: loot, other things to use, people, exits, and ladders, ropes, grapples,
  jump spots and climbing walls, and a quieter knock for crates, barrels and lamps you can smash
  (they come last, so they don't drown out a chest). Each kind can be switched off in the
  Navigation settings.
- Marks: press K to mark where you stand and type a name for it. Marks are the scanner's new
  Marks category, so where is it, guide me and autowalk work on them; autowalk turns you the way
  you faced when you made it. H renames and J deletes the selected mark. Marks are kept between
  sessions, per level, in paintedaccess_marks.txt.
- Defeated enemies are announced ("Lancelier, 56, defeated"), the last one in a battle too. The
  mod lost track of an enemy the moment it died.
- QTEs: each result is read out ("Perfect", "Success", "Miss"; a plain success was missing, and a
  failed press no longer says "Miss" twice), and a second, higher double tick
  marks the perfect zone: the game counts a press as perfect only in the last quarter of the
  window, so the first tick (window open) gives a plain success.
- Character gauges: Select + X in battle reads the current character's gauge: Gustave's
  Overcharge, Lune's stains ("Stains, Fire, Ice"), Maelle's stance, Sciel's Sun and Moon charges,
  Verso's rank, Monoco's mask. On an enemy's turn it reads every party member's. The same line is
  in each party member's review list, where Lune's stains were missing.
- The game's short tutorial hints in the world ("climb", "grapple", "crouch" and so on) are read
  out. They pop up for a few seconds and were never read before.
- The objective command no longer points at tutorial hints, or at story points already done in
  an earlier session. After the Spring Meadows climb it pointed back down the wall at the climbing
  hint.
- Climbing walls. Guide and autowalk now know the game's handhold walls (the way up to the
  Indigo Tree in Spring Meadows is one). Autowalk climbs walls with a single way up: it faces the
  wall, presses Square and climbs from hold to hold. Guide tells you when one is coming up.
- On any climbing wall, each handhold you reach tells you where you can go: "up, up left", and
  "push up to get off" at the top. As sounds too: a knock for each way, panned left or right and
  higher for up. The setting "Climbing wall guidance" picks speech, sounds, both or off.
- The scanner lists climbing walls where you get on and off.
- Guide no longer keeps searching while you stand where the route can't go any further. It
  searches again once you or the target move 2 m.
- Routes no longer squeeze through gaps narrower than you: each step of a route is checked
  with your full width, not a thin line, so autowalk goes round instead of getting wedged.
- When autowalk gets stuck, its next try really goes another way. It marked the spot, but
  straightening the route took it back through (a narrow gap by a crate at the Lumière festival).
- After a stall, autowalk now walks the detour instead of skipping its first turns because they
  were close, and it gives up after three stalls in one place instead of trying forever.
- Autowalk turns the camera to face what you walked to when you arrive, so pushing forward
  goes to it. Guide mode leaves the camera to you.
- The log notes each Square press outside battle: what the game would interact with, and which
  way the character and camera face (for the "arrived but Square does nothing" case).
- Free aim at parts: while aiming, Select + right stick left/right moves between enemies only, and
  up/down through each enemy's name and a line for each spot you can shoot: "helmet", "left upper arm", "lamp", or where it sits when
  the game gives it no clear name. Up and down pick one; the aiming tone then leads to it, and a
  higher tick plays while the crosshair is on it. Nothing says which spots are weak: the damage
  numbers and the game's hit sounds tell you.
- Grapple points are where you use them, everywhere: the scanner, "where is it" and guide all point
  to the spot where Square works, not to the anchor it pulls you to.
- People are no longer remembered as walls. The map looks through characters, and each route goes
  round where people stand when it's planned (or through, if there's no way round). A companion
  stood on a walkway had made a false jump and an 11-second search.
- Standing room beside walls: a spot where the body doesn't fit at the centre of its square is tried
  20 cm away from what it touched, so walkways along invisible walls are no longer lost.
- Subtitles are read: lines spoken with no conversation box (in battle, in cutscenes), as the
  game shows them. A line the conversation box just said isn't repeated. The game's own
  subtitles setting must be on, as a sighted player would need it.
- In-world dialogue is read: the party's lines while exploring, shown with a portrait and no
  conversation box ("Maelle, ..."). The "Read subtitles" switch covers these too.
- Settings, Speech: "Read conversations" and "Read subtitles" switch each off (both on by
  default; `[speech] dialogue` and `subtitles` in the ini).
- Repeat last line: hold Select, D-pad down, or F3, anywhere.
- The sound glossary is now a category in the settings menu: each sound by name, and Cross or
  Enter plays it. Its chord (right stick down) and F7 are gone; old `sound_glossary` lines in the
  ini are reported as unknown and can be deleted.
- Character page (game menu): opening it, or switching character, says name, level, experience
  and health. Combat stats and attributes are reviewed with the battle review commands: next
  section (headline, Combat Stats, Attributes) and next line. Weapon, pictos and skill slots say
  their section when focus enters it, "empty" for an empty slot, "Level 1", and a skill's "3 AP".
- Skill tree: each skill says its name and state: "learned", its cost ("3 points"), "locked" or
  "can't afford"; then its AP cost and description. A secret skill says only "locked" and what
  unlocks it, as the screen shows. (Built from the game's scripts; not yet tried in game.)
- Skill tree, after a first try: opening it says the skill points to spend and, away from a Rest
  Point, that skills can't be learnt there. Lune's stain icons are named in descriptions
  ("Consumes 2 Earth Stains"); a stray "+" is gone; "1 point". The skills page no longer reads
  the designer's sample skill as it opens, and its list reads each skill's tooltip.
- Review buffers on the menu pages follow focus, as in battle: the focused skill or picto first
  (name, AP or level, stats, Lumina cost, its description a sentence per line), then the page's
  own (the skill tree's points), then the character sheet. Moving focus starts them over.
- Settings menu: Controller commands and Keyboard commands are each split into groups:
  Navigation, Explore and marks, Battle and menu pages, General.
- The Stop command is gone: guide and autowalk stop when their button is pressed again. Repeat
  last line moves to Circle (it was D-pad down), and help has no controller default (it's the
  settings menu's last entry; F1 still works). D-pad left and down are free. A saved
  `paintedaccess.ini` keeps its own bindings; a leftover `stop` line is ignored (logged until the settings are next saved).
- Wardrobe: the list name (Outfit, Haircut) is no longer cut off by the game focusing the same
  item twice.
- The victory screen's opening line includes outfits and haircuts dropped, by name ("Messy Bun,
  Haircut"): the unlock notice shown with it has no name.
- Picto mastery: pictos say "2 of 4 wins" or "mastered", read from the four pips on their
  icon, in the Pictos list, equipped slots, the character page, the review buffers and the
  victory screen's party lines (there, as the pips fill).
- Lumina page: each Lumina says its name, "Lumina cost 5", and its state as drawn: active,
  from equipped Pictos (can't be turned off), unavailable (can't be afforded), favourite; then
  its description. Toggling says active or inactive and the points left. The review buffers
  cover the page: the focused Lumina, the points, then the character sheet. The character
  page's Lumina list also says "Lumina cost".
- Outfits and haircuts: an unlock found while exploring says whose it is and which kind ("New
  Outfit Unlocked, Maelle, Haircut"); battle loot says the kind after the name. The wardrobe
  says the list's name (Outfit or Haircut) on entering it, and "equipped" on the one worn.
- Positions count every item in a list, including buttons the game wraps in a widget of their
  own: the Expedition Flag menu says "Rest, 1 of 4" and "Learn Skills, 4 of 4" (it said "1 of 2"
  for Rest and nothing for Upgrade Attributes and Learn Skills).
- Spoiler fix: Gustave's weapon cards no longer read the passive effects the game hides for him
  (they're the ones the weapons get later). Lists the game hides are no longer read anywhere.
- Opening Learn Skills reads only the node focus settles on (the skill tree focuses two nodes while
  it's being built, before it opens). Focus on a page that hasn't opened yet waits for it to open.
- Attributes (at an Expedition Flag): opening says the points available, said again only when
  points are confirmed (it followed every change before). A row says "Vitality 0, scaling C, 1 of
  5"; each change says what it does: "Vitality 0 to 1, Health 150 to 165, 2 Points Available". Its
  buffer is the focused attribute alone: its value, grade, the combat stats the game highlights for
  it (each with preview, breakdown and description) and the points left.
- Character menu: the selected character's name is said as the menu opens and on every switch
  (the portraits are pictures only). The character page's opening line no longer repeats it.
- The log records each controller button press ("[pad] pressed Cross"), to trace unexpected screen
  changes.
- Weapons page: a weapon in the list says its name and level, then its card: power, element (an
  icon in the game, named from it), the attributes it scales with and their grades, and its
  passive effects by upgrade level, the ones not reached yet said as locked. Hiding the cards in
  the game stops this. The equipped weapon's card is a buffer of its own after the focused one.
- Skills page: the AP cost is said once (focus said it, and the tooltip said it again).
- Lune's skills say the stains they generate, shown in the game as a row of icons: "Generates
  Ice Stain" on the skill tooltip (skills page, skill tree, in the buffer) and on battle skill buttons.
- Skill descriptions: words the game styles as keywords ("Burn", "Marked") are said once, not
  twice; the game's line breaks separate sentences again; no stray space before punctuation.
- Pictos: an equipped picto reads its whole card cleanly ("Dodger, Level 1, Speed 12, ..."); a
  picto in the list says its name and level, then its card's stats and description.
- Pictos page: an empty slot says "Empty" and its position, not the hidden sample picto
  ("Lorem Ipsum") the game keeps in it.
- Attribute points: each attribute says its value and grade; left and right say the new value,
  the combat stats it changes and the points left. (Not yet tried in game.)
- Expedition journal: an entry not found yet says "locked" instead of its title, which the game
  shows only as a faint ghost (a spoiler otherwise).
- Chroma pick-ups say "125 Chroma obtained" rather than "Chroma x125 obtained".
- Confirmation dialogs and each new conversation line cut off whatever was being said, so
  skipping through a conversation keeps up.

- Opened chests leave the scanner (the game's own "looted" record).
- The guide beacon is quiet while the game is paused, while the game holds the player's movement
  (conversations, scenes), and while another window is in front.
- Guide no longer says the first distance twice ("south, 70 metres", then "70 metres"), and
  stays quiet while the next route point is under 2 m away.
- Guide stays quiet during jumps, drops and grapple flights, and for a moment after landing, then
  says the new direction and distance once.
- Guide's distance count goes up as well as down: walking away from the route says the distance
  each time it grows another 10 m.
- Compass points are single words ("northeast"), and snapping the camera says just the point.
- New default controls (hold Select, then): snap camera on the right stick (up, left, right),
  ledge guard on D-pad up, objective on D-pad right, help on D-pad left. The mod button counts as
  held after 100 ms (was 150). Existing settings files keep their own bindings.
- Wording: "walk there" is now "autowalk", and the mod says X, Select and Start for Cross, Share
  and Options.
- Navigation: targets more than 80 m away (up to 200 m) now get a full route instead of "no full
  route". Routes no longer tell you to drop down where there's floor or a curb under the edge, and
  shouldn't ask for jumps over curbs either. Jumps are logged in detail.
- Compass points now follow each level's own north, as the game's compass shows it (Lumière's
  north was the mod's east before). Affects the facing command and compass directions.
- Navigation: Direction words setting (settings menu, Navigation; ini `[navigation] directions =
  camera | compass`). Compass makes guide and the scanner say "northwest" instead of "ahead left".
- New command: snap camera to compass. Turns the camera to the nearest of the level's 8 compass
  points and says which, so up on the stick (or W) is that direction. Snap camera left and right
  turn it to the next point either way. No buttons yet: set them in the settings menu.
- When the game turns the camera by itself (respawn after a fall, teleports, super-jump pads, the
  end of a scripted camera, R3's recentre), the mod says the new facing ("Facing east").
- Fixed: after a camera cut with the stick held, the game keeps moving you the way you were going
  until you let go; guide, auto-walk and the ledge guard now follow that too, instead of the new
  camera.
- Navigation: a route found after you'd moved on (jumped off a ledge, walked away) is searched
  again from where you are, instead of read out from where you were. Drops are logged in detail.
- assetdump: `find <type> <filter>` lists matching exports from any number of assets, in memory.
- Scanner: story trigger zones have their own category, Story triggers, after Enemies, and are left out
  of Everything; Objects is real objects only (the player's own grapple cable is gone from it).
  Lumière's mime is under Enemies. The story point command selects into Story triggers.
- Navigation: routes use ropes that have been let down, from either end. Story trigger zones and
  grapple points count as reached once you're inside them, so raised ones no longer search for
  ages or never arrive.
- Picking up an item or currency says "obtained" after it ("A flower for Sophie obtained").
  Weapons, pictos and upgrades already said their own heading ("New Weapon").

- Fixed: auto-walk could stop the moment it started, every time, when the game reused memory
  in a way that made the mod think a menu kept opening.
- Navigation: routes no longer tell you to drop down where an invisible wall stands at the edge.
- Battle: the timeline is now the first entry of the review lists (hold Share, right stick left
  and right), after the chosen skill while you pick a target. Its lines are who acts now, then
  each turn after, one per line (right stick up and down). Whoever acts now is no longer said
  twice (the old timeline command did that). The separate timeline button (Cross)
  is gone; an old `timeline` line in the ini is reported as unknown and can be deleted.
- Victory screen: up and down in a section no longer jump back to the party; the headline is the
  first section; party lines read "Level 1" rather than "Level, 1".

- Navigation: guide directions flip less: they point a few metres along the route instead of
  at the next corner, and change only once clearly in the new direction.
- Chapter title cards ("Prologue", "Lumière") are read as they appear.

- Navigation: a route no longer starts on a floor below where you stand (guiding to the
  flower at the start of a new game searched for 4 seconds and gave up).
- The victory screen: opening it now says only the headline (Victory, XP, the no-damage bonus,
  Chroma, and anyone who levelled up). The rest is in sections on the battle review buttons
  (hold Share, right stick left and right): Party (each member's level and XP), Battle Loot,
  Kills, and Battle stats; right stick up and down moves through a section. Party members were not read at all before.
- Lists the game builds at run time (party members, loot, pictos) are now read wherever they
  appear; they were skipped.

- Battle: damage and heals no longer repeat the fighter's health afterwards ("Goblu, 25, 30",
  "Gustave, plus 40"): review the fighter for it. Defeats are still said.

- Dialogs no longer say "dialog", and closing one no longer re-reads the item you were on (after
  confirming Load game, the save slot was read again).

- A settings menu in the game: hold Share and press Options, or press F2. Every setting and
  every command binding, in categories (Speech, Controller, Combat, Navigation, Controller
  commands, Keyboard commands), plus the help. D-pad or arrows move, Cross or Enter picks,
  Circle or Escape goes back. Changes take effect at once and are saved. To rebind a command,
  pick it and press the new button or key; whatever had it before swaps over.
- Help has moved off Options, which now opens the settings menu: hold Share and push the right
  stick left, outside battle (F1 still works everywhere). An ini with help on Options is moved
  over at start.

- Battle: a third damage setting, `damage = instant` in [combat]: each damage number is spoken
  the moment it appears (with the fighter's name first, unless the last number was theirs), and
  no health line afterwards: review the fighter for that. Defeats and heals are still said. Useful in free aim, to compare shots. `each` (the default)
  and `total` still say the numbers together once the health settles.

- Navigation: jumps use the game's real speeds (run read live, since story sections can hold you
  to a walk; sprint 720) and its full-strength air control. Short gaps are a standing jump: stop
  at the edge, then jump with the stick held, which auto-walk now does itself and guide
  describes. Jumps need ground for their full real distance, and arriving waits for landing.

- Fixed: on a slow start the mod could give up on menus for the whole session ("could not attach
  to the game's menus"). It found the game's text function a moment before that function's class
  was ready and treated that as a failure; it now waits and tries again.

- Battle: parry and dodge results are spoken from the game's popups: "Parried", "Dodge",
  "Perfect" (a perfect dodge). When an enemy dodges your attack the popup is over the enemy, so
  its name comes first. Sounds for what the game shows on an enemy before its attack: can only be
  parried (two clicks), can only be dodged (a falling whoosh), a gradient attack (a slow rise);
  and for the jump counter window. QTEs tick when the ring reaches its target (not with the
  game's Automatic QTE option on). There is still no cue for when to parry or dodge: the game
  shows none.

- Free aim: "Free aim, N AP" when it opens. A soft tone comes from the nearest enemy (or the one
  picked with Share + right stick left/right): panned left or right, higher when it's above the
  crosshair, quicker as you get closer. On target, a steady higher tick and the enemy's name, as
  the game tints the crosshair. Free aim in exploration has the same tones towards shootable
  things in reach. The sound glossary includes the new sounds; cue_volume covers them.

- Navigation: routes climb high ledges only where the game allows a climb (its "Climbable"
  surfaces), up to the game's own climb height, instead of avoiding every climb over 1 m. Jumping
  over things standing in the way (a flower stall's pots read as a gap) is a last resort and is
  announced as "jump over it". Auto-walk's jumps that land further than planned count as landed,
  and after a failed move it waits for the new route.

- Navigation: guide directions are said only when they change, and the distance counts down
  every 10 m. Jumps are checked with the character's whole body (a route had planned a jump
  through a railing-like obstacle). Arrival is measured from the feet, so standing under a
  chest on a ledge no longer counts, and a route that can't get further says how far above or
  below the target is. Route searches are faster: weighted towards the target, more of each
  frame while waiting for the first route, and no repeated searches for a partial route.

- Button names follow the device the game shows prompts for: keyboard keys while it's in keyboard
  and mouse mode, controller buttons otherwise (CommonUI's input type, found once at the title).
  The input type is logged on each switch ("game input type -> ...").

- Cutscene pause screen is read when you pause a cutscene (Cross): "Pause, Cross, Continue,
  hold Circle, Skip, Triangle, Photo Mode" (Photo Mode only when the game offers it).

- Confirmation dialogs on a controller say which button does what, as the game's prompts show
  it: "Hold Cross, Confirm. Circle, Cancel." (on controller the options can't be moved between;
  each has its own button, and dangerous ones need Cross held for a second). Switching between
  keyboard and controller with a dialog open reads the prompts again.

- tools/assetdump: reads the game's packed assets, Blueprint logic included (see its README).
- The chosen-skill tooltip and the action banner are judged shown the way the game shows them
  (read from their assets), not by opacity.

- Battle: while a skill, item or gradient wheel is open, the review buffers are only its skills;
  once you choose one, its name is said as the targeting tooltip appears, and the buffers become
  that skill (name and description) followed by the fighters.
- Battle: the action banner is read: the name of the attack, skill or item being used, as the
  game shows it at the top of the screen. Seen for enemy skills; untested for the party's actions.
- Load Game: the screen's heading is read before the first save slot.

- Speech interrupts only when you've just pressed something: the first line spoken within 50 ms
  of a button, key or stick push cuts off current speech (it's the answer to your press); anything
  after it, and everything the game does on its own, including confirmation dialogs, queues.
- Status effects are announced when gained or ended, on party and enemies ("Gustave, Silence";
  "Gustave, Silence ended"). Only statuses the HUD shows an icon for are read, in the review lists
  too; the game's internal bookkeeping buffs stay silent.

- New navigation, **not yet tested in the game** (see docs/navigation.md):
  - Guide me and walk there now use the mod's own map of the world instead of the game's
    navmesh, so routes go round obstacles and know jumps, sprint jumps, drops, climbs, ladders,
    ropes, grapple points and short-jump spots. Drops that would send you back to a checkpoint are never used. The guide says each
    move ahead of time; walk there does the moves itself (`auto_moves = false` to stop and be
    told instead).
  - Ledge guard, as in The Last of Us Part II, on by default: a warning sound when you walk
    towards a drop, and the stick is held back at the edge; keep pushing for 2 seconds to drop
    anyway. The warning is an octave lower if the fall would send you back to a checkpoint (the game's
    only fall penalty: it fades out and puts you back; there's no fall damage). Toggle with hold Share +
    right stick up (F6).
  - Navigation sounds, with placeholder tones; put your own WAV files in a `sounds` folder.
    Hold Share + right stick down (F7) plays each sound with its name. `cue_volume = 0` turns
    them off.
  - The scanner lists things from the game's actor list instead of searching every object, so
    it no longer stalls a frame.
  - Objective (hold Share + right stick right, or F8): says the objective the game shows, and
    where the nearest story point is, as in The Last of Us Part II's navigation assistance. It
    becomes the target, so guide me and walk there take you to it. It can lead to an optional
    conversation too.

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
