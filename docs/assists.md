# Assists

Optional help beyond parity with sighted players, in the settings menu's Assists category and
`[assists]` in paintedaccess.ini. Every assist starts off (the user's call, 2026-12-17: it's a
single-player game, so players choose). Everything outside this section still follows the parity
rule in AGENTS.md. Code: `src/ui/assists.cpp`. Each assist changes one of the game's own values,
read from its scripts; the game's value is remembered and put back when the assist is turned off.

Status: built 2026-12-17, **untested in play**.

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

## Longer strike reach (`strike_reach`)

From BP_jRPG_Character_World: `GenerateExplorationAttack` sweeps a box (`DashAttackHitBoxHalf Size`,
60 cm each way) from the `ExploAtkArrow` component `DashAtkHitBoxSize` (250 cm) forward, rotated to
the stick's direction (`ComputeActorRotationDuringAttack`), or the way the character faces with
the stick at rest. The first actor hit with BPI_ExplorationAttack gets `ExplorationAttacked`,
which starts the battle.

Mod: both are doubled (500 cm, 120 cm) on the current world character; a new character (level
change) is seen and changed too. Which trace channel the sweep uses (4) and so whether walls stop
it is not checked.

## Strike range ping (`strike_ping`)

Every 0.7 s while an enemy is in reach: the strike cue, panned and pitched from the enemy's
direction relative to the camera (lower behind), like explore's pings. In reach: across, within
the arrow's offset + sweep length + box half size + 50 cm for the enemy's body; up or down,
within the box's half height + 100 cm. Enemies counted: world enemies
(BP_jRPG_Enemy_World_Base_Seamless) not hidden, `CanBeAttacked`, and not already struck. Quiet
when explore and guide are (battle, menus, conversations, cutscenes, the text prompt). Logged as
`[assists] strike ping:` when an enemy comes into reach and when none is left.

The 50 cm and 100 cm are guesses at an enemy's size, to tune in play: if the ping sounds and the
strike misses, they're too large.

## Enemy awareness (`enemy_awareness`)

From BP_jRPG_Enemy_World_Base_Seamless: an enemy notices the player within
`DetectionDistancePeripheral` (any direction), or within `DetectionDistance` inside its vision
cone with a clear line of sight. `DetectionProgress` then fills over `DetectionProgressDuration`
(scaled by the player's gait and distance); when full the enemy reacts and chases. A chase goes on
within `AggroVisionRange`. `ShouldReactToCharacter` refuses when `EnableDetection` is off.

- normal: the game's values.
- reduced: the three distances halved, `DetectionProgressDuration` doubled.
- none: the distances 0 and `EnableDetection` off.

Unaffected: walking into an enemy (`EncounterCapsuleRange` overlap) and striking it both start
the battle, since neither looks at these values. Enemies the level scripts send at you
(`RoomsTriggeringAggro`, the forced-aggro timer, `AggroMaxRange`) still come, in every mode. The
whole world's enemies are listed 4 times a second (GetAllActorsOfClass) only while a mode other
than normal, or the strike ping, is on.

To check in game: `[assists] awareness` lines as enemies come into the level; that an enemy in
"none" doesn't turn to you, and that touching it still starts a battle.
