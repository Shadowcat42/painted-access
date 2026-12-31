# Combat reader

The design from 2026-12-08, then findings by date. The reader is built and in use; where a later
section or the code differs from the design, the design is out of date.

Modelled on Say the Spire 2 (bradjrenshaw): game events spoken as they happen, everything else on
demand through review lists, and every announcement switchable in the ini.

**Rule: parity with sighted players.** The mod speaks only what the game shows on screen. Each
item has two marks: whether the data field has been seen in a log or the SDK, and whether the
game *visibly shows* it. An item whose display is unconfirmed doesn't ship until it's confirmed.

Marks: **[seen]** confirmed; **[to check]** exists, contents not yet seen in a log; **[unknown]**.

## 1. Spoken as it happens (each one switchable)

| Event | Data | Shown to sighted players |
|---|---|---|
| Turn start: whose turn; party HP, AP | CurrentCharacter, CurrentHP, CurrentAP **[seen]** | portrait life bar and AP counter widgets **[seen in SDK]**; what they display **[to check]** |
| Character's own mechanic: Maelle's stance, Lune's stains, Sciel's foretell, Verso's perfection, Gustave's overcharge, Monoco's mask | **[verified from scripts]**; Overcharge read in game, Stains reader untested | portrait's WBP_UniqueMecanic, the widget the character's BPI_UniqueMechanicComponent made (see "Character gauges") |
| Damage and healing | CurrentHP **[seen]** | life bars; numbers on screen **[to check]** |
| Shield gained or lost | CurrentShieldPoints **[to check]** | WBP_CharacterShieldCounter on the portrait **[seen in SDK]** |
| Status gained, changed, gone | buff name, stacks, turns **[to check]** | portrait StatusEffectsBox / BattleBuffBox **[seen in SDK]**; whether stacks and turns are displayed **[unknown]** |
| Enemy break bar full / stunned | StunBreakBarCurrent/Max, IsStun **[to check]** | WBP_BreakBar exists **[seen in SDK]**; when it is shown **[unknown]** |
| Enemy attack can't be dodged / blocked, gradient | IsCurrentAttack… flags on the stats component **[seen in Blueprints]** | an effect on the enemy (FX_Parry, FX_Dodge; gradient: explosion and screen effect) **[seen in Blueprints]**. Jumpable: no cue found. See "Timing, defense and free aim" |
| Deaths, battle won or lost | partly done | yes |

## 2. Review lists (on demand)

As in Say the Spire's buffers, there is one list per fighter: party members first, then enemies in
screen order. Each list holds these lines:

- Name, HP, shield.
- AP (party only).
- Gradient charges (party only, the same on every member: the gauge is the party's). Read from the
  battle manager's GradientGaugeSystem: AvailableCharges, MaxCharges (3), CurrentProgress (0..1 to the
  next charge). Each AP spent adds ProgressPerAPSpent (0.05), so 20 AP is a charge. Said only while the
  screen's WBP_GradientChargeGauge shows: it is collapsed until someone has a gradient attack
  (IsGradientChargeUnlocked). The AP key says it after the AP, once. A gradient attack's card shows its
  cost in the AP icon with SkillCostType 2 (GradientAttack): that is charges, not AP. The skills page
  lists only SkillType 1; the skill tree has three gradient attacks per character, secret until unlocked, their cost
  told apart by the page's SelectedSkillAsset.SkillType. A gained charge is said when the
  gauge's widget is told (WBP_GradientChargeGauge_C.OnGradientGaugeChanged); spending one isn't.
- Character resource (party only).
- Break bar (enemies).
- One line per status, with the number its icon shows ("Burn 3"). Only Burn, Blight and
  Barbapapa icons carry a number (a WBP_Buff_*StackCounter in the slot's
  Overlay_CustomizationContainer, shown when the total is over 1). Turns left are never read: no
  icon or panel shows them (WBP_jRPG_BuffSlot is an icon; WBP_BuffInfoPanel shows name, stat
  arrows and description), though BP_BattleBuffInstance holds TurnDuration and the log has it.
  A change in the number is announced like a new status ("Mime, Burn 5").

Controller: the right stick, as in Say the Spire 2 (the user's suggestion). Battle input contexts
(from the log's input bindings) use the right stick only in free aim (camera) and R3 to skip a turn
(IMC_Battle_PlayerTurn). IMC_UI_ScrollEntry maps the right stick's up/down to menu scrolling; whether
that context is active in battle is **[unknown]**. In the SDK, the scroll action is handled by
WBP_ScrollHint, which sits in WBP_UniqueMechanics_DescriptionText, the character-mechanic
description shown in battle **[seen]**; when that text is up is **[unknown]**. Each turn now logs
every live right-stick mapping (EnhancedPlayerInput.EnhancedActionMappings) to settle it. So the review uses Share + right stick: with
Share held the mod hides the stick from the game, so it can't move the free-aim camera or scroll
anything. Whether plain right stick (no Share) is safe in battle can be checked later from the
game's active input contexts.

| Command | Controller | Keyboard (to be decided) |
|---|---|---|
| Next / previous fighter | Share + right stick right / left | `]` / `[` |
| Next / previous line within the fighter | Share + right stick down / up | Page Down / Page Up |
| Details of the current line | Share + Square | Home |
| Battle timeline (exists) | Share + Cross | `\` |
| Quick status of party member 1–4 / enemy 1–n | none | 1–4 / Shift + 1–9 |

Needs: the mod layer to treat right stick directions as chord inputs (one flick past a threshold
is one press, no repeat while held), and the stick hidden from the game while Share is held.

The lists are rebuilt from live data on every press, so they are never stale.

## 3. Skills

- When the skill wheel opens, each skill is read with its button, AP cost, stock and availability: once per battle and when
  something changed, or every time with `[verbosity] repeat_skills` (2026-12-29).
  Fixed in this build: the reader was looking up the wrong widget name.
- Descriptions: while a skill wheel is open, Share + the skill's button reads its description
  instead of using the skill. The mod hides the button from the game while Share is held. Logged
  this build so we can see what the description text holds **[to check]**.

## 4. Settings

An `[combat]` ini section with on/off for each event type in section 1, plus a terse/verbose choice
for numbers ("150 of 150 HP" vs "150").

Built: `damage = each | total | instant`. each and total wait until a fighter's HP has been steady
for 1.5 s, then say the hits (each number, or their sum). instant says each number
within a tick (100 ms) of the HP drop, as the popup appears, and nothing more after.
No mode repeats the health: the player reviews the fighter for it (user, 2026-12-10). Heals are said
as "plus N" once HP settles; defeats as before. Planned for the mod's own in-game settings menu (user, 2026-12-10).

## Open questions for the player

- Which events should be on by default?
- Status descriptions: on demand only, or also when a status is first applied?

## Findings from the first logged battle (2026-12-08, Gustave vs the training Punching Ball)

- **Right stick:** during the player's turn the live mappings bind only R3 (IA_Battle_SkipTurn);
  outside the player's turn nothing on the right stick. The stick axes are free in this battle.
  Free aim and the mechanic-description scroll were not exercised, so Share + right stick stays.
- **Gustave's Overcharge:** the portrait mechanic widget (WBP_PortraitUniqueMechanic_Overcharge_C)
  reads "3, /10" etc.: the charges shown on screen. Readable as "Charge 3 of 10".
- **Character gauges (2026-12-15, from the scripts).** WBP_HUD_Battle_CharacterPortrait asks the
  character's unique mechanic component for a widget (CreatePortraitWidget) and keeps it in
  WBP_UniqueMecanic. Only Overcharge and Stances have text; the rest are icons:
  - Lune, WBP_PortraitUniqueMechanic_Stains: four slots (left, top, right, bottom) coloured from
    BP_StainHolderComponent.StainQueue, one EAttackType per slot (1 Physical, 2 Fire, 3 Ice,
    4 Lightning, 5 Earth, 6 Dark, 7 Light, 8 Void; 0 hides the slot). Read counted ("2 Ice, Light"):
    the message builder drops a part equal to the one before, which had merged repeats.
  - Maelle, WBP_PortraitUniqueMechanic_Stances: StanceText, the stance's display name.
  - Sciel, WBP_UniqueMechanicForetellState: her Sun/Moon/Twilight charges, read as "Charges, Sun 1".
    One card shows at a time: with a Sun charge up, a gained Moon charge's card stays collapsed (and the
    other way round; OnChargeChanged), though its count text is set.
  - Foretell itself is a status on enemies (BP_BattleBuff_Foretell), 10 at most each, 20 in
    Twilight (the game's tutorial). Its icon always shows the count (WBP_BuffWidget_Foretell,
    TextBlock_Counter). The mod said it without the number until 2026-12-25. Status numbers are said
    once they've held for half a second.
  - Verso, WBP_Perfection_Letter_Gauge: rank letter (component CurrentRank: 1 D .. 5 S) and the
    fill to the next rank (CurrentPercentage 0..1).
  - Monoco, WBP_MaskWidget: the icon of TransformMaskComponent.CurrentMask (1 Balanced, 2 Heavy,
    3 Caster, 4 Agile, 5 Almighty; the names match DT_UniqueMechanic_Transform_Masks).
  The mod reads each the way its script draws it (battle.cpp mechanic_line): a line in the party
  member's review list, and mod + Triangle in battle (the current character; on an enemy's turn, each
  party member's). Exports kept in assets/mechanics.
- **Shield, overdrive:** 0 throughout (nothing gave a shield). **Break bar:** not read: the
  fields are 64-bit integers, which the engine layer doesn't read yet (logged -1). Fix needed.
- **Statuses:** none logged; none were applied in this battle as far as the log shows.
- **Skill descriptions** are read from the game's description widget, e.g. "Low Physical [ ] damage.
  5 hits. Critical Hits generate 1 additional Charge". Keyword icons (`<keyword id="Element_Physical"/>`,
  `CriticalHit`, `Gustave_Charges`, `Break`) aren't resolved yet, and separate text pieces run
  together ("Charges 1 hit").

## Victory screen (2026-12-10)

`ui/results.cpp`. On opening (once the XP counter settles), the headline only: header, "1 XP",
the no-damage bonus when shown, Chroma, and "Name Level Up" for anyone whose level-up text shows.
While the panel is up the battle review commands review it instead: fighter left/right moves
between sections (the headline under the screen's header, Party, the loot heading, Kills, Battle
stats; empty ones are left out), detail up/down through a section's lines. The screen reader
calls `summary` every tick, so only a new panel resets the review (it reset on every tick at
first, and every press went back to Party: 2026-12-10). Kills is one number:
the screen shows portraits with no names. Stats are read "Highest Damage 413" (no colons).
Not checked in game yet: whether `LevelUpText` is reachable as a property of the XP bar, and
what a party line sounds like (name, level widget, XP bar text, pictos).

## Prototype status (2026-12-08)

Built: Share + right stick review (fighters left/right, details up/down; keyboard `[` `]`, Page Up/Down).
The timeline is a buffer (the battle manager stands for it): first in the list, after the chosen
skill's tooltip while targeting; "Timeline, <now>", then a line per coming turn. It replaced the
timeline command (2026-12-10).
Lines: name + HP; AP (party); shield if above 0; mechanic widget text through `gauge_words`
(confirmed only for Gustave's Overcharge); one line per active buff by name, or "No status effects".
Not yet: details command (status descriptions), break bar (64-bit fields), enemy HP parity check,
whether every active buff (passives from pictos?) is actually shown on the HUD.

## Targets (read from the game's scripts, 2026-12-21)

- The selection is the player controller's AC_jRPG_TargetingManager: `TargetedCharacters` (one, or a
  whole group), and `TargetGroups`, what left and right step through (ShiftTargetingGroup; it stops at
  the ends). RequestActionExecution gets TargetedCharacters.
- `CurrentHoveredCharacter` on the battle manager is not it: UpdateMouseTargeting sets it every tick
  from a trace under the mouse pointer, whatever the input device. The mod read it until 2026-12-21,
  and changes were announced up to 3.7 s late, or not at all.
- TargetGroups is sorted by GetBattleSpotIndexLeftToRight: enemy spots 0, 1, 2, 3 stand at places
  1, 2, 0, 3 from the left, party spots 0, 1, 2 at 1, 0, 2. So spot 0, the first target, is in the
  middle, and numbering by spot read 3, 1, 2.

## HP on screen (checked in the SDK, 2026-12-08)

- **Party:** the portrait's WBP_HUD_CharacterStatusBar has text blocks txt_life, txt_Slash and
  txt_life_MaxValue, so the HUD shows "150 / 150". Speaking party HP as numbers is parity.
- **Enemies:** the overhead widget (WBP_Battle_CharacterOverheadState and its Boss variant) holds
  WBP_CharacterHealthBar. That has a progress bar (ProgressBar_HP), a break bar, shield points and
  StackedDamageText (damage numbers), and no text for current or max HP. Bosses add a name text.
  No game setting for showing enemy HP numbers turned up in a search. So sighted players see
  enemy HP as a bar plus the damage numbers. The mod's "252 of 252 HP" for enemies is more than
  they get; the matching readout is the bar's fill (a percentage) and the damage dealt.
- Caveat: this is from the class layouts. A text bound inside a nested widget wouldn't show
  there, but none of the nested health-bar widgets has an HP text either.

- **Shields:** `WBP_CharacterHealthBar` shows an icon for each shield point and recolours the bar while there are any (read from its
  script, 2026-12-30). So the target line says "Shield N" after the health, as the review lines do.

## Damage, break bar, statuses (2026-12-08, mime fight)

- **Damage numbers:** WBP_HUD_DamageFeedback pops up from BP_jRPG_Character_Battle_Base
  (SpawnDamagePopupFromDamages), the base class of party and enemy characters, so both get
  numbers [SDK; party popups not yet confirmed in a log]. The mod takes each HP drop as a hit;
  two hits landing in the same 100 ms tick would merge into one number.
- **Break bar:** StunBreakBarCurrent/Max are int64; now read (int64_prop). Shown under the enemy's
  health (WBP_BreakBar). Review line as a percentage; "break bar full" once when it fills
  [whether the fill is the moment the game shows something is unknown].
- **Buff names:** Dumper-7 renamed the property "Name" to "Name_0" (it clashes with UObject's own
  Name), so the reader found nothing. The real name is "Name".

**Affinities (2026-12-19, from the game's scripts; not yet seen in a log).** Each hit makes its own
WBP_HUD_DamageFeedback (SpawnDamagePopupFromDamages), whose Construct passes the hook. Beside the
number it writes BattleDamages.BaseTypeAffinity: 2 "Weakness!" (damage x1.5), 3 "Resistant" (x0.5),
4 "Nullified" (x0), 5 "Absorbed" (but an absorbed hit makes no such popup: only a heal number,
WBP_JRPG_HPHealing with Reason 4, which shows "Absorbed" beside it; seen 2026-12-28, Glaise and Earth); nothing for 1, neutral (ST_BattleTooltips; the enum's values
don't follow its names' numbers). `battle::on_damage_popup` queues the word; check_hp joins it to the
HP drop, or says it alone after 250 ms when no health was lost. A critical (IsCriticalHit, gold number)
is said after its number. The element (FinalAttackElement; its icon shows for all but Physical) goes
only to the damage log, the last review list: every popup this battle, newest first, up to 100
(user, 2026-12-19: a log rather than a setting). Each line names the attacker (SourceCharacter),
except for DamageReason 2 BuffEffect and 6 Lumina; a status's popup shows its own name
(TextBlock_ReasonFeedback, "Burn"), read instead. The battle HUD object stands for it in the list.
"Damage log" is said on cycling to it, before the newest hit; it isn't a line of its own.

## Dynamic buffers (2026-12-08)

The buffer list is rebuilt on every press from what's on screen. While a skill, item or gradient
wheel is open, its active column's cards come first (heading, then the card's description text a
sentence per line), then the fighters. Opening, closing or switching column resets the position.

## Timing, defense and free aim (2026-12-09, from the game's Blueprints)

Read with tools/assetdump and kismet.py: BP_jRPG_Character_Battle_Base, AC_jRPG_CharacterBattleStats,
AC_jRPG_BattleManager, WBP_HUD_QTE, BP_QTEManager, WBP_JRPG_Missed/Countered, BP_FreeAim,
WBP_HUD_AimTarget, ST_UI_BattleMenu.

**Parry and dodge window: nothing on screen.** Pressing parry or dodge starts the window
(`StartDefensiveMove` sets DefensiveMoveImmunityStartTime/EndTime); a hit landing inside it is
parried or dodged (`TryParryHitFromCharacter`, `TryDodgeHitFromCharacter`). The enemy-turn HUD
(WBP_BattleInput_EnemyTurn) shows only the four defense buttons and a locked state after a press.
Timing tells are in the enemy's animation, effects and sound. So the mod gives no timing cue by
default; the opt-in dodge and parry cue does (docs/assists.md).

**Attack kind: shown as effects on the enemy.** `StartUndodgeableAttack` spawns FX_Parry (parry
only), `StartUnblockableAttack` FX_Dodge (dodge only), `StartGradientAttack` an explosion plus a
screen post-process (it also sets undodgeable). Jumpable is a flag set at the hit,
but the attack's sequence announces it: BP_FX_JumpFlare, a flare on the enemy that plays its own sound
(SFX_FB_IconWarning) as it appears, usually 0.7 to 1.3 s before the hit. The tutorial card says attacks
announced with a Jump flare must be jumped and can't be parried or dodged. 58 of the 64 sequences with
a known jump hit have it, and 5 of the other 518 (2026-12-28). It plays whatever the mod's settings.
Mod: with the dodge and parry cue off, the jump sound plays with the flare (untested in play).
After a successful jump, the HUD's WBP_Battle_JumpCounterHint shows the button (with slow motion)
while CanDoJumpCounterAttack is set. Mod: a sound on the gradient and jump counter flags' rising edge.

**No attack is parry-only or dodge-only.** A search of every packed asset (100,791, 2026-12-29) finds
the first two functions and their flags only in the two Blueprints that define them, so the mod's sounds for them were
removed. What does stop a dodge or a parry is on the party member: the Bound status (AddDodgeLock; from the Mask Keeper,
Noire and a Gault variant), the Luminas Successive Parry (no dodge), The Best Defense and Passive Defense (neither), and
Stun, Frozen and Charmed (all defence). A gradient attack can't be dodged or parried normally, a jump attack only jumped.
`StartGradientAttack` is in 27 sequences, mostly 0.4 to 0.9 s before the hit. **[to check in game:
whether the effects have sounds of their own]**

**Defense results: popups.** WBP_JRPG_Countered "Parried" (no grades), only for a parry the attack
doesn't let you counter (`CanBeCountered` false); one you can counter shows the counter instead. WBP_JRPG_Missed "Dodge", or
"Perfect" when IsPerfectDodge: the hit landed within the parry window's length of the dodge press.
The same "Dodge" popup shows over an enemy that dodged by stats (your attack missed). Mod: speaks
the popup's text, with the enemy's name first when it's over an enemy. ST_BATTLE_FEEDBACK_JUMP
("Jump") exists; where it shows is not traced.

**QTEs (WBP_HUD_QTE).** `StartQTE` plays a start sound and an appear animation lasting PreDuration,
so the ring closes on its target when the window opens; then a progress bar runs for
ValidityDuration. Results have their own sounds (UI_Battle_QTE_Miss / _Success_Regular /
_Success_Perfect) and "Perfect!". The Accessibility option Automatic QTE shows "Auto". Mod: a tick
on OnAppearAnimationFinished, skipped when ShouldDoAutoQTE. **[to check in game: that the tick
lands at the window's start under the QTE slow motion]**

**QTE grading (2026-12-15, from the scripts).** The press: the world controller's IA_Battle_QTE
event runs the hero's "Try Activate Skill Combo" -> BP_BattleSequenceTimeline.TryActivate. Window =
[start, start + ValidityDuration] in real time, start = when the ring appears + AnticipationDuration
(the widget's PreDuration), so it opens as the appear animation ends. Perfect = the last quarter
(IsInPerfectWindow: within (end - start) / 4 of the end). A press outside the window, a second
press, or none fails. The result reaches the ring (QTE manager OnSkillComboAction -> widget
OnAction, or StopSkillCombo -> StopQTE on a timeout), which clears IsActive and runs
PlayFinalAnimation: corner colour and, on a perfect, the Perfect notification animation. Seen in
game (2026-12-15): perfect = orange (green channel 0.60) + the animation, success = white (1.00),
miss = red (0.05). A failed press grades every ring of the skill at once; said once. All Blueprint to Blueprint, none through ProcessEvent.
Mod (combat_cues.cpp): rings tracked from their Construct; a second, higher cue at the perfect
zone (window open + 3/4 of ValidityDurationRealTime); when IsActive drops, "Perfect", "Success" or
"Miss" from the animation and the corner colour.

**Defeats.** AC_jRPG_BattleManager.OnEnemyKilled moves the enemy from Enemies to DeadEnemies at
once (then OnEnemyKilledEvent, CheckBattleEnd). The HP watcher reads PlayerCharacters, Enemies,
DeadPlayerCharacters and DeadEnemies, so the killing blow is seen; the line is the name, the
damage (as the damage mode says) and "defeated". When the last enemy dies, waiting lines are
flushed before the battle is let go. The killing blow and the empty Enemies list arrive on the same
poll (seen 2026-12-16: the Mime's last hit was never logged), so a flush also speaks a change seen
on that poll. The dead enemies' HP is logged at battle end to check this.

**Free aim.**
- Battle: the manager's UpdateFreeAimHover sets CurrentHoveredCharacterFreeAim from a camera trace;
  hovering tints the crosshair (WBP_CrossHair.SetCrossHairTintInteract) and enlarges the enemy's
  health bar. Per enemy, not per body part. Shooting is on while the hero's
  BP_FreeAimShooterBattleComponent.IsAiming; shots cost AP (shown on the AP counter).
- World: BP_FreeAim (BP_FreeAimControlComponent on the world character), IsInFreeAimMode; the
  crosshair tints whenever FreeAimTargetData.HitActor is set. Shootable things implement
  BPI_FreeAimTarget_World. UpdateFreeAim traces from the aim camera straight ahead for AimReach
  (180 m seen) on TraceTypeQuery5, WorldInteractive (ECC_GameTraceChannel3, DefaultEngine.ini), and
  keeps the hit actor only if it's a target. Walls (BlockAll) block that channel. The target is
  often a small shape away from the actor's centre: the Jar who needs light (Spring Meadows quest)
  is hit on freeAimTargetSphere, 55 cm, on its hammer 2.4 m out; it's disabled until the quest
  starts (IsFreeAimTargetDisabled).
- Mod, world (2026-12-17): the tone points at the shape that blocks the aim ray (its shape
  components answering Block on WorldInteractive, largest first; else its colliding bounds), and
  only at targets the ray can reach: nearest to the crosshair first, each checked with the same
  trace from the camera (up to 8 a pulse). The tick while on target is the game's own HitActor.
  Before, it pointed at every target's centre within 180 m, walls or not (63 at the Jar), so it
  could never lead onto the hammer. Logged: each target class once (shapes, radius), "tone towards".
- Aim spots (2026-12-17, from the survey below): any part blocking the ray, mesh or shape
  (K2_GetComponentsByClass PrimitiveComponent, GetCollisionResponseToChannel), placed at its bounds'
  middle with its smallest half-extent as the radius (KismetSystemLibrary.GetComponentBounds); the
  largest such part. Nothing blocking: the actor's colliding bounds.
- Picking (user, 2026-12-17): mod + R1 / L1 while aiming step through the targets the ray reaches
  from here, nearest first: "Lamp, 12 metres, 1 of 3". The tone then follows the picked one, even
  if something steps in front, and the tick plays only when the crosshair is on it. A picked target
  that breaks or leaves reach is dropped. Names: the game's own for enemy groups and talking
  characters (the Jar, the Portier), else by class (strings::world_target_words).
- Battle, same rule (user, 2026-12-17): with an enemy picked in the review lists, the tick plays
  only while the crosshair is on that enemy. Before, it kept ticking on the previous one while the
  tone came from the new one.

**World target survey (2026-12-17).** `assetdump grep BPI_FreeAimTarget_World`, then each parent
class's children; dumped to assets/worldaim, read by tools/assetdump/worldaim_survey.py
(assets/worldaim/survey.md). WorldInteractive is blocked only by the BlockAll and Destructible
profiles or a component's own responses; the FreeAimTarget profile doesn't block it.
- Breakable props (BP_EnviroDestructible_Props: barrels, crates, pots, books, crystal, mirror, toy
  blocks, toy box; Destructible profile): hit on the mesh. Probably most of the 63 at the Jar.
- Breakable lamps (BP_Parent_BreakableLamp): an 86 cm sphere.
- Paint-cage locks (BP_FreeAimTarget_Parent / _Button / _Trigger): hit on an invisible half sphere,
  94 cm in radius. They also carry a FollowSpline (the light's flight to the cage), which reports
  blocking the ray though nothing can hit it; with the widest bounds (625 cm) it was taken as the aim
  point until 2026-12-19, so locks were never reachable. Whales and rays had the same fault. Only
  MeshComponents and ShapeComponents count now.
- Quest characters: the Jar who needs light (55 cm sphere on the hammer), the Spirit Portier
  (25 cm sphere: the smallest found).
- BP_GPE_AttackTrigger (50 cm sphere) and children: a line-trace variant, the door-maze trigger,
  the crow in the Visages bonus level.
- Sirène's jellyfish platforms (BP_GPE_Jellyfish): a 150 cm sphere and a cylinder.
- Visages' moving eye (86 cm sphere); a blue whale (five 4 m spheres) and a manta ray (20 cm, but scaled up
  to 8 to 10 m in the level: `[aim] world target` lines). For big ones any part of any of its shapes in the open counts, the middle of the largest first (`reaches_some`).
- World enemies (BP_jRPG_Enemy_World_Base_Seamless, ~200 classes): FreeAimBoxCollision is sized to
  the enemy's bounds at run time (UpdateFreeAimCollisionBox); the export doesn't show it blocking
  WorldInteractive, so what the ray hits on an enemy is checked in play (the log's target lines).
- BP_WorldSkill_Syph_Arrow names the interface but has nothing blocking; BP_Destructible_Mirror
  (Gestral Village) and the crystal and mirror props have no parts of their own (set by the parent
  or the placed actor).
- Weak points (BP_FreeAimTargetPart: Body, Head, Legs, Custom, with DamageMultiplier) are invisible
  collision shapes, drawn only in debug. A hit on one shows only in the damage number.
- Mod: speech on start; a steady tick plus the enemy's name while on target; otherwise a tone from
  the nearest live enemy (or the fighter picked in the review lists), panned by its horizontal angle
  from the camera's centre, pitched by its vertical angle, pulsing faster as it gets closer. It
  aims at the enemy's DamagePosition (where damage numbers appear), not at weak points.

**Aiming at parts (user, 2026-12-14).** Every aimable point on an enemy is listed, never marked as
weak: the damage numbers and the game's hit sounds tell the player what pays off.
- From the scripts: each part (BP_FreeAimTargetPart) has BodyPartType (0 Body, 1 Head, 2 Legs,
  3 Custom), DamageMultiplier and child shapes (ValidChildren). Body/Head/Legs hits deal base ×
  multiplier; Custom hits leave the regular path to the enemy's own script. The hit sound depends
  on the type (Head: SFX_Hits_FreeAim_HeadShot; Custom: SFX_Hits_FreeAim_WeakPointExplo; else
  normal), and the crosshair plays a matching shoot animation. Separate targets (lamps, masks,
  bubbles) are actors in the enemy's ExternalFreeAimTargetActors.
- Mod: while aiming, the review lists hold only the living enemies (left/right), and each enemy's
  list is its headline (the centre), then a line per part and separate target, named by what it is: words in the component's name or the bone it rides on
  ("helmet", "left upper arm", "lamp"; core::part_name, strings::part_words). "WeakPoint" and
  "WeakSpot" in a name are dropped, never spoken. With no known word: kind ("body", "head", "legs",
  "part") and where it sits as the camera sees it ("upper left"). Numbered when two are alike,
  left out once nothing is left to hit (user, 2026-12-24; numbers don't change). If the chosen one is
  spent, the aim goes back to the enemy's centre at once and stays there. Up/down picks
  the point the tone follows; a higher tick plays while the crosshair is on it: the game's own shot
  ray (ComputeFreeAim3rdPersonTargetLocation, MouseTargeting channel; Tracer::shot_ray) meets one of
  its shapes. Separate targets also count within their angular size. Each enemy's parts are logged
  once per aim (name, kind, multiplier, bone, radius), and each shot: what was chosen and what the ray was on.
  Covered (user, 2026-12-27): the same ray is sent at 31 points over the target ten times a second. None meets
  it: its line says "covered", and a change while it's chosen is said ("Covered", "Not covered") once it lasts 0.6 s. Some
  do: the tone leads to the middle of what shows (core::best_showing). Case: the Ultimate Sakapatate raises its
  shield at 80% health (Phase1Percentage) in front of its shoulder, which takes three hits (WeakSpotHP), after which the
  shield is gone for good; breaking it stuns it and shows "shoulder weakspot is exposed" (whether that uncovers it is untested), but in a duel its two turns can use the stun up.
  Whether one is spent asks K2_IsCollisionEnabled; until 2026-12-24 it asked for a name that doesn't exist, so
  spent targets stayed listed as live.
- Catapult Sakapatate (BP_EnemyBattle_AS_PotatobagMage): two parts, one at each end of its
  catapult, both on PotatoBagMage_HeadAC_Bone001 (hence "head", "head 2"). Both handlers run the
  same code on one shared count (WeakSpotHP 3): the third hit on either breaks the catapult, it
  explodes, and both switch off. They are thin plates (25 and 20 cm to each side, 55 and 45 cm up),
  which the ball estimate took as 45 and 37 cm. In the logs to 2026-12-24 only "head 2" was hit;
  two shots with "head" chosen hit nothing at all, most likely past the plate **[to check]**.
  A shape's size follows Unreal's scaling rules (core::ball_radius and beside it), as many shapes are
  scaled unevenly: the Ultimate Sakapatate's shoulder, a 50 cm ball with z scale 14, counted as 7 m
  and always read as on target (2026-12-24). Flat or long boxes are still taken as a ball of their
  mean half-side.
- Survey of all enemy battle Blueprints: tools/assetdump/freeaim_survey.py over assets/enemies.
  The exports (168 MB, git-ignored) and the table (freeaim_survey.md) are in assets/enemies.
  Results (2026-12-14): 91 of 447 enemy Blueprints have parts or separate targets.
  - Bones: head 35, none (on the root) 32, pelvis 10, spine 14, feet 6, hands 4, arms 5, legs 4, and
    enemy-specific bones (Lampmaster lamps, Demineur's ball, Licornapied's eyes and gloves).
  - Component names often say what the part is: helmet, glove, lamp, mirror, mask, balloon, mine,
    dark hole, sword, stick, rock, tail, chest, hand, arm, thigh, calf, foot.
  - Shapes: 46 box, 46 capsule, 39 sphere. 12 parts carry their own mesh or effect (Niagara), so they
    show on screen: e.g. the Lancelier's head, Volester's spine, Eveque's chest, Creation's dark hole.
  - Separate targets (registered): Benisseur's bubble, Sirene's summon, Cruler's weak spot,
    Lampmaster's lamps, Braseleur's box, Clone Claire's weak spot, Paintress's orb, Scavenger's
    floating head, Creation's black hole, Gestral balloon, thrown masks, the Visages' masks.
  - RegisterExternalFreeAimTarget also adds a separate target's own BP_FreeAimTargetPart to the enemy's
    FreeAimTargetParts, so each was listed twice (the Cruler's weak spots, in old logs). The mod lists the part only.
  - Lampmaster (scripts, 2026-12-25; untested in game). First phase: four loose lamps that drift; a shot puts a lit one
    out (IsOn), a dark one takes no hit, so it leaves the list until relit. Second phase, the Lamp Trial: the four lamps in its hands
    (BP_FreeAimTarget_LampL1, L2, R1, R2) flash once each in a new random order, at 1.5, 2.2, 3.0 and 3.7 s of
    SEQ_LampMaster_LampRitual (Idle2LampEvent(index) into CurrentFreeAimLampArray; the same sound for each, at the lamp).
    Shoot them in that order: each right one gives 1 AP and a right-answer sound, all four cancel the attack and
    hurt it; one wrong shot fails the trial. A hit lamp can't be hit for 0.5 s, so it leaves the list and comes back. The Alpha flashes five times from three lamps
    (L1, L2, R1), repeats possible (FXLampPuzzle_EventKey(index) into "Lamps Map"). The mod speaks each lamp as it flashes.
  - Not trusted from the export: BodyPartType and DamageMultiplier (the template shows
    "DamageMultiplier[11]", a misread). The mod logs both at run time.
