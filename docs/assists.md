# Assists

Optional help beyond parity with sighted players, in the settings menu's Assists category and
`[assists]` in paintedaccess.ini. Every assist starts off (the user's call, 2026-12-17: it's a
single-player game, so players choose). Everything outside this section still follows the parity
rule in AGENTS.md. Code: `src/ui/assists.cpp`. Each assist changes one of the game's own values,
read from its scripts; the game's value is remembered and put back when the assist is turned off.

Status: built 2026-12-17. The first play log (2026-12-19) shows no errors, and strike reach, the
ping and awareness `none` applied. Wider windows and awareness `reduced` are **untested in play**,
as is the strike height fix below.

## Wider dodge and parry windows (`wider_windows`)

From BP_jRPG_Character_Battle_Base: `ApplyDifficultySettings` sets `DodgeImmuneDuration` and
`ParryImmuneDuration` from DT_Balancing_BattleDifficultySettings by the battle's difficulty:

| Window | Story | Expeditioner, Expert |
|---|---|---|
| Dodge | 0.5 s | 0.22 s |
| Parry | 0.35 s | 0.15 s |

A dodge or parry press starts `StartDefensiveMove` with that duration; a hit inside it is dodged
or parried. The parry and dodge animations play slower in proportion (rate 0.15 / window and
0.22 / window), as they do on Story. The dodge window is then scaled by the
character's and the battle's dodge window modifiers (`GetDodgeImmuneDuration`); the parry press
uses the plain value.

Mod: each tick of a battle, any party member's window below Story's is raised to it. Turning it
off calls `ApplyDifficultySettings` on those characters. Story's other changes (weaker enemies,
from the `_Easy` archetype tables) are not applied. Gradient parry and jump windows are unchanged.

To check in game: the `[assists] windows:` log line at a battle's first turn; that dodges and
parries feel wider; that the perfect dodge still shows.

## Dodge and parry cue (`press_cue`, `press_lead`)

Status: built 2026-12-19. Two play logs that day: all 10 known attacks had one cue, and the real hits
came 0 to 21 ms from the predicted time. In the second, at 350 ms, all 4 were avoided; three of the
presses came 35 to 70 ms before the hit. Play log of 2026-12-20: 66 cues over 11 attacks (Luster,
Bruler, Cruler, Giant Bruler, Troubadour), each hit 17 ms early to 33 ms late; Cruler's jump attack
was jumped 3 times of 5. Its one keyframe-timed attack (Cruler_JumpAOE) worked. The Mime's two
attacks had no cue then; traced afterwards, they predict its logged hits to within 32 ms.
By 2026-12-30 the saved logs hold real hits for 65 attacks, about a tenth of the table, among them the script-timed
Volester and Luster. **Untested in play**: gradient cues, the Gestral Dragoon, and most of the rest.

The game has no "parry now" signal. A press starts a short window on the party member, and the hit
(`ReceiveDamage` on the target) checks whether it's still open when it lands. The cue plays
`press_lead` ms (default 300, a guess) before the hit, in real time, for each hit of a combo:
`defend.wav` (dodge or parry), `defend_jump.wav` (jump) or the existing `gradient.wav`.

- **Hit times.** Most attacks are level sequences (`SEQ_...`). `tools/assetdump/hit_times.py`
  follows its event keys through the director and the enemy's script to the damage call, with
  Delays added and the hit's kind read from PerformStandardHit's arguments. `attack_table.py`
  writes them, with the sequence's slow-motion curve, to `src/core/attack_table.inc`, along with the
  other kinds below: 636 entries, 2265 hits. Enemy files are extracted from
  `Characters/Enemies` and, for the Mime and Golgra, `Characters/Gestrals`.
- **Marker names can hold anything** ("Hit x1,2", "HitNormal+fx", "... (Director BP)"). Until 2026-12-28
  such names were cut short, which lost hits in 14 attacks: the Glaise's later earthquakes, the
  Braseleur's hammer combos, four Lancelier attacks. `kismet.fn` now makes them plain for the tracing tools.
- **Damage an enemy does to itself is no hit** (`without_self_damage` in hit_times.py). Until 2026-12-29 the
  Greatsword Cultist cutting themself got a cue in all three of their attacks. No other attack in the table changed.
- **Battle keyframes.** Most sequences mark their hits with `BattleKeyframes` tracks (value 2, "action
  effect"). The game counts them as it reaches them, on the sequence's own clock, and calls the
  handler the enemy bound with `BindActionEffectEvent`, passing the count; the handler decides what
  each does. `tools/assetdump/effect_hits.py` runs each handler once per keyframe and follows it to
  the damage call: 450 of the 611 sequences with keyframes hit. A sequence's clock starts where its
  playback range does, which can be before zero (Golgra): key times are kept as they are. The rest are buffs, or hit through
  something they spawn (below). Conditions that follow from the number, the enemy's defaults or the flag that
  chose the sequence are decided. A hit that depends on the battle's state (Simon's following swords)
  is left out when within 0.6 s of a sure one. Renoir's versions share sequences but hit
  differently, so some entries are named "sequence class" and are looked up first.
- **Rebuilding the table** (each script takes up to a minute; `B` is the two parent classes,
  `BP_jRPG_Character_Battle_Base.json` and `BP_jRPG_Enemy_Battle_Base.json` in `assets/mechanics`):
  `python tools/assetdump/hit_times.py assets/enemies assets/enemies/hit_times.json B`,
  `python tools/assetdump/script_hits.py assets/enemies assets/enemies/script_hits.json B`,
  `python tools/assetdump/effect_hits.py assets/enemies assets/enemies/hit_times.json assets/enemies/effect_hits.json B`,
  `python tools/assetdump/attack_table.py assets/enemies/hit_times.json assets/enemies/script_hits.json assets/enemies/effect_hits.json assets/enemies/timeline_hits.json assets/enemies/projectile_hits.json src/core/attack_table.inc`,
  after `python tools/assetdump/timeline_hits.py assets/enemies assets/enemies/timeline_hits.json B` and
  `python tools/assetdump/projectile_hits.py assets/enemies assets/projectiles assets/enemies/hit_times.json assets/enemies/effect_hits.json assets/enemies/projectile_hits.json B`.
- **Script-timed attacks.** Some enemies count down to the hit with Delay nodes in their own script,
  from an animation montage (Volester, Gestral Dragoon) or from the sequence's start (Luster, two
  Gestral bullies). `tools/assetdump/script_hits.py` (same arguments as hit_times.py, output
  `assets/enemies/script_hits.json`) finds them: 8 attacks. A montage's attack runs on the game's
  clock (`GetTimeSeconds`, what Delay uses) from the montage's start. Volester turns to its target
  first, so the same shot lands 2.72 s or 2.92 s into its sequence; from the montage it is always
  2.72 s.
- **Blueprint timelines.** The Potier's pots and the Braseleur's trail along the ground use neither a
  sequence nor a montage: a timeline component on the enemy has event keys that call the hit.
  `tools/assetdump/timeline_hits.py` checks every enemy; only those two hit this way. The time is the
  component's `GetPlaybackPosition`. A pot that was shot off (`TurretRight`, `TurretLeft`) gets no
  cue. With the right pot gone the script starts the timeline at 0.6, which the position shows.
  In play before this was built (log of 2026-12-28) the pots' hits came 25 to 50 ms before the table's
  times. A Potier variant (Alternative3) fires six in a row through a third timeline, whose cue also
  sounds for a pot that's gone. The new cues themselves are untested in play.
- **Projectiles, slashes and anything else an enemy spawns.** Built 2026-12-29. The enemy spawns the thing, binds its hit
  event and launches it, often at three different moments; the thing then counts its own flight, with a Blueprint timeline
  or a Delay of fixed length. `tools/assetdump/projectile_hits.py` runs the scripts against a clock instead of following
  their paths: keys, keyframes, spawned things, timelines, Delays, event dispatchers. It added 29 attacks and hits in 13
  more. What spawned things do is in `assets/projectiles` (`assetdump dump assets/projectiles <name>.uasset`; "no script
  for" under "lost" in the output names one that's missing).
  - Checked two ways. It finds the other tools' hits too, by other means: 2822 of 2872 rows agree. And the Reaper Cultist's
    dark projectiles (SEQ_CultistFlying_Skill1) come out at 3.467, 5.0 and 7.3 s; the hits in two logged plays came at
    3.500, 5.033 and 7.333 s. **No other projectile attack has been checked in play.**
  - The Lampmaster's lamps only shoot while they're lit, which the table doesn't know, so an unlit one still gets a cue. Those
    within 0.6 s of a sword blow are left out.
  - Benisseur's trial throws 14 bubbles in the first round and two fewer in each later one; rounds share sequences, so the last
    cues of some rounds have no bubble.
- **A branch left wired to "true"** in two attacks of the Sakapatate boss (PotatobagBoss_ShieldPunch and StunGrenade) had the
  old tools follow a wait that never runs, so until 2026-12-29 those cues came 1.37 s late. The two methods disagreeing
  showed it. Neither has been met in a log.
- **Not covered.** The Braseleur's drones (they wait a random time), the Troubadour's trial (some of its projectiles are meant to
  hit you), and attacks with no marker.
- **Simon's following swords** (2026-12-30, `with_following_swords`, not in the table: they depend on his phase). His script
  (`TriggerExtraHit`) repeats hits 0.4 s apart. The three combos: once in phase 2, twice in 3, three times in 4 and 5, never the
  hit to jump. The ultimate sword (third to sixth hits) and light speed (all but the last): once, from phase 4. Full contact: never.
  The normal Simon goes from 1 to 3; the Divergent Star starts at 4 and has `UseRandomSwords`, so which swords strike is read
  from `RandomSwordsUsageArray` when the cue is due. Checked against 24 repeats in the log of 2026-12-30 (long combo, phase 2);
  the cues work in play (same day, phase 2: 95 hits over his six attacks, 17 ms early to 48 ms late). Phase 3 and the Divergent Star are untested.
- **Where the attack is now.** `BP_EpicBattleSequenceActor_C` -> `LevelSequenceActor` ->
  `GetSequencePlayer` -> `GetCurrentTime`, each frame, so pauses and slow motion are followed. The
  curve only matters for the last stretch. Checked offline against event times in the log of
  2026-12-19: mostly within 35 ms over whole attacks; the drift in one long attack (270 ms over 15 s)
  doesn't build up in the cue, which starts from the live time.
- **Branches are all followed,** so a listed hit is one that can happen. Some cues may come with no
  hit. Hits under 40 ms apart count as one; a hit under 120 ms after the last cued one has no cue.
- **Gradient once.** The game's gradient effect starts 0.3 to 1.7 s before the hit, and its cue used
  to play then. With this assist on and the hit known, it plays at the moment to press instead.
- **Jump counter cue** still means the window after a successful jump. The game
  announces a jumpable attack itself with a flare and a sound, usually 0.7 to 1.3 s ahead (Jump flare,
  docs/combat-reader.md); this assist's jump sound marks the moment to press.
  With the assist off, the same sound plays as the flare appears (`on_jump_flare`), since the game's is hard to hear.

Log (`[presscue]`): each attack's start and whether it's in the table, each cue, each damage, dodge,
parry or jump with the nearest expected hit and how long after the cue, and expected hits where
nothing was seen (normal for a target that died or a branch not taken). Parries are read from the
battle manager's `SuccessfulParryFeedback`, since a parry you can counter has no popup. Code: `src/ui/press_cue.cpp`,
`src/core/attack_cue.*`.

## Longer strike reach (`strike_reach`)

From BP_jRPG_Character_World: `GenerateExplorationAttack` sweeps a box (`DashAttackHitBoxHalf Size`,
60 cm each way) from the `ExploAtkArrow` component `DashAtkHitBoxSize` (250 cm) forward, rotated to
the stick's direction (`ComputeActorRotationDuringAttack`), or the way the character faces with
the stick at rest. The first actor hit with BPI_ExplorationAttack gets `ExplorationAttacked`,
which starts the battle.

Mod: the length and the box's width are doubled (500 cm, 120 cm each way) on the current world
character; a new character (level change) is seen and changed too. The height stays the game's
60 cm each way. It was doubled at first, and four strikes soon after a ping started no battle
(2026-12-19). The sweep is a BoxTraceMulti on channel 4, WorldInteractive, starting 20 cm above the
character's centre (about 90 cm up), so a box reaching 120 cm down dips about 10 cm into flat
ground. The BlockAll profile blocks that channel, so such ground would end the sweep at its start;
BlockAll walls stop it too. That this caused the misses is a guess;
the aim (below, strike ping) is the better-supported cause.

With strike reach or the ping on, each strike is logged as `[assists] strike hit:` or
`strike missed:` with the nearest enemy's distance, height and angle off the character's facing
when the strike began. A hit can also be a breakable.

## Strike range ping (`strike_ping`)

Every 0.3 s while an enemy is in reach (0.7 s until 2026-12-22, when explore mode's pings became every 0.6 s): the strike cue, panned and pitched from the enemy's
direction relative to the camera (lower behind), like explore's pings. In reach: across, within
the arrow's offset + sweep length + box half size + 50 cm for the enemy's body; up or down,
within the box's half height + 100 cm. Enemies counted: world enemies
(BP_jRPG_Enemy_World_Base_Seamless) not hidden, `CanBeAttacked`, and not already struck. Quiet
when explore and guide are (battle, menus, conversations, cutscenes, the text prompt). Explore mode
plays the same sound for any enemy in sight, but half as often. Logged as
`[assists] strike ping:` when an enemy comes into reach and when none is left.

The 50 cm and 100 cm are guesses at an enemy's size, to tune in play: if the ping sounds and the
strike misses, they're too large. The ping doesn't check for walls in between.

**Aim.** The ping is panned as the camera sees it, but the strike ignores the camera: with the stick
at rest it goes the way the character faces. In the log of 2026-12-19 the camera was 1 to
32 degrees off the enemy at four position checks around the strikes, while on six misses the
character faced 37 to 166 degrees away; the one hit
was at 18. So with the ping on, a strike aimed within 45 degrees of the enemy in reach (by the stick,
or by the camera with the stick at rest) turns the character to it, and keeps it turned until the
sweep hits (it runs 0.22 to 0.61 s after the start). The strike log adds how far off the aim was and
`turned to it`. **Untested in play.**

## Enemies don't wander (`enemies_stay`)

Roaming enemies (E_AiStates 0 and 1) walk at `RoamingSpeed`, which `SetAiState` copies to the movement
component's MaxWalkSpeed. While on, both are 0 in those states. Noticing and chasing are unchanged
(a chase sets `MovementSpeed`); for those, see enemy awareness. An enemy that has chased you stays
where it gave up. Off puts the game's speeds back. Log: `[assists] stays put:` per enemy, and once if
one moves over 1.5 m from its place anyway. **Untested in play.**

## Enemy awareness (`enemy_awareness`)

From BP_jRPG_Enemy_World_Base_Seamless: an enemy notices the player within
`DetectionDistancePeripheral` (any direction), or within `DetectionDistance` inside its vision
cone with a clear line of sight. `DetectionProgress` then fills over `DetectionProgressDuration`
(scaled by the player's gait and distance); when full the enemy reacts and chases. A chase goes on
within `AggroVisionRange`. `ShouldReactToCharacter` refuses when `EnableDetection` is off.

- normal: the game's values.
- reduced: the three distances halved, `DetectionProgressDuration` doubled.
- none: the distances 0 and `EnableDetection` off.

Pétanks keep the game's values in every mode, and `enemies_stay` leaves them alone: they can only be
fought once they've noticed you and run onto their base (navigation.md, Pétanks).

Unaffected: walking into an enemy (`EncounterCapsuleRange` overlap) and striking it both start
the battle, since neither looks at these values. Enemies the level scripts send at you
(`RoomsTriggeringAggro`, the forced-aggro timer, `AggroMaxRange`) still come, in every mode. The
whole world's enemies are listed 4 times a second (GetAllActorsOfClass) only while a mode other
than normal, or the strike ping, is on.

To check in game: `[assists] awareness` lines as enemies come into the level; that an enemy in
"none" doesn't turn to you, and that touching it still starts a battle.

## Jumps and climbs on a hold (`jump_help`)

The user's idea (2026-12-24): guide says what to do, but a small ledge wants a direction finer than words
give; they fell about seven times from one hop by hand. "The idea is that if you just tap, you wanna do it yourself."

Guide on, standing still (under 100 cm/s) within 3 m (by the route) of the take-off of a jump, sprint jump or mantle: X is
held back from the game (`core::HoldOrTap`). Let go within 300 ms, the game gets the press then; held on,
autowalk's own code does that one move (`g_r.assist`), then control returns once the player stands. On the
move nothing is held back, so running jumps aren't late. Tap or hold makes no difference to the game's jump
(always 96-99 cm), so nothing is lost by it. A stick already pushed towards the jump doesn't cancel it;
letting go and pushing again does. The route isn't replanned meanwhile. The jump key does the
same (2026-12-29, played): the keyboard hook keeps the press from the game and, let go early, the mod presses the key itself for 80 ms.

**In play (2026-12-24):** 8 holds on the Sanctuary's cage climb, 7 done; it got the player to the top. The miss was a
sprint jump pressed as the feet left the edge (`takeoff_lead` in nav_route.cpp now allows for the frame rate; not
tried yet). Within 1.5 m was too near: several presses 2 to 3 m off just hopped. Log: `[nav] jump assist: ...`, `done`, `failed`, `cancelled`. Without guide it
does nothing: finding the landing from where the player faces would be a second step.

## Travel on the world map (`map_travel`)

The user's idea (2026-12-28): places already reached shouldn't need the walk back, such as the Gestral Village through
the Sanctuary. World map only, on foot only, and you arrive outside the entrance. Tried in play 2026-12-28: to the Gestral Village entrance, 166 m away, arrived outside it.

Select an entrance in the scanner, then hold D-pad right with Select (or B), twice within 3 s. `travel` in `nav.cpp`:

- **The move**: `ChangeMapByAssetName` with the world map's own name and the arrival point's tag, the way a flag's "back to
  the world map" does it, loading screen included. The game keeps that button back until later in the story; the assist
  only goes between places on the world map, so it doesn't leave a level.
- **Where**: the nearest `BP_jRPG_MapSpawnPoint` to the entrance. In the level data all 69 entrances have a different one
  nearest, 10 to 130 m off, most within 40 m.
- **Been there** (`core/travel.h`): the level is in the game's visited list, and the entrance is in a part of the map that's
  been discovered (`IsLocationInUnlockedSection`). The visited list is by level, and the five beaches are one level, so
  where a level has several entrances the mod must have seen the player at this one: walking into its box, or coming out
  at its arrival point. Kept in `data\entrances.txt`, one file for all saves.
- First try (2026-12-28): every place was turned down. `Call` refuses functions with a parameter type it doesn't know, and
  neither the 2D position of the discovered test nor the tag of the map change was on its list; the refusal counted as
  "not discovered". Both are now (`supported_param`), and a question that can't be asked says "Travel didn't work".
- Log: `[travel]`.

To check in game: that the ground is there on arriving; that "At X" comes once you have control; what became of the
enemies; that a beach not reached yet is refused.

## Autoaim (`auto_aim`)

The user's request (2026-12-29), in battle and in the world. Built from the scripts. **Battle works in play** (2026-12-29: on
target in 0.1 to 0.35 s, up to 38 degrees off; every logged shot was on its target, chosen parts included). **World**: turns to its target and
settles on it (a whale and a manta ray at 78 to 105 m, log of 2026-12-29), and the user says it works; no log shows whether a shot hit. Code: `steer_battle`,
`steer_world`, `enemy_spot` and `world_auto_aim` in `src/ui/combat_cues.cpp`. It only turns the aim camera; the player shoots.

- **Battle**: while `BP_FreeAimShooterBattleComponent.IsAiming`, the character's tick sets its yaw to its starting direction plus
  `LookX`, and the shoulder arm's pitch to `LookY` plus breathing (up to 1.5 degrees) and recoil. The stick only adds to those two, clamped
  by `ClampAngleForLookLeftRight` and `ClampAngleForLookUpDown`; autoaim writes them through the same clamps.
- **World**: `BP_FreeAim` turns `SpringArm_FreeAim` to the control rotation each tick and sends its ray from `ChildActorAimCamera`, so
  autoaim sets the control rotation.
- Each frame takes out 0.4 of the angle left, measured at the aim camera's component, not the rendered view (that blends for 0.5 s).
- **Which target**: the one picked with the review or target commands, a body part included; else the nearest to the
  crosshair, kept until it's dead, gone or (world) out of the shot's reach for 0.6 s. For an enemy with no part picked: where its damage
  numbers appear if the game's shot ray would hit it there, else its middle, else a part that can be hit.
- Moving the camera stops it until 0.5 s after; then it takes the nearest to where the player left it, unless one is picked. It says it each time, the same one too (the user wants that, 2026-12-29).
- Log: `[aim] autoaim: ...`: the target taken, the spot, and "on X" once within half a degree.

To check in the world: that shots hit; that
the camera doesn't swing about when something passes in front.
