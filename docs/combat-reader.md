# Combat reader: design (draft for review)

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
| Character's own mechanic: Maelle's stance, Lune's stains, Sciel's foretell, Verso's perfection, Gustave's overcharge, Monoco's mask | **[unknown]** | portrait slots StanceSlot, StainsSlot, ForetellSlot, PerfectionSlot, OverchargeSlot, TransformMask **[seen in SDK]** |
| Damage and healing | CurrentHP **[seen]** | life bars; numbers on screen **[to check]** |
| Shield gained or lost | CurrentShieldPoints **[to check]** | WBP_CharacterShieldCounter on the portrait **[seen in SDK]** |
| Status gained, changed, gone | buff name, stacks, turns **[to check]** | portrait StatusEffectsBox / BattleBuffBox **[seen in SDK]**; whether stacks and turns are displayed **[unknown]** |
| Enemy break bar full / stunned | StunBreakBarCurrent/Max, IsStun **[to check]** | WBP_BreakBar exists **[seen in SDK]**; when it is shown **[unknown]** |
| Enemy attack can't be dodged / blocked, must be jumped, gradient | IsCurrentAttack… flags **[to check]** | **[unknown]**. Leave out unless the game shows a cue. If its only cue is a sound, it's already accessible |
| Deaths, battle won or lost | partly done | yes |

## 2. Review lists (on demand)

As in Say the Spire's buffers, there is one list per fighter: party members first, then enemies in
screen order. Each list holds these lines:

- Name, HP, shield.
- AP (party only).
- Character resource (party only).
- Break bar (enemies).
- One line per status, with its stacks and turns left. A detail command reads the game's
  description of the status **[to check: Description text]**.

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

- When the skill wheel opens, each skill is read with its button, AP cost, stock and availability.
  Fixed in this build: the reader was looking up the wrong widget name.
- Descriptions: while a skill wheel is open, Share + the skill's button reads its description
  instead of using the skill. The mod hides the button from the game while Share is held. Logged
  this build so we can see what the description text holds **[to check]**.

## 4. Settings

An `[combat]` ini section with on/off for each event type in section 1, plus a terse/verbose choice
for numbers ("150 of 150 HP" vs "150").

## Open questions for the player

- Which events should be on by default?
- Status descriptions: on demand only, or also when a status is first applied?

## Findings from the first logged battle (2026-12-08, Gustave vs the training Punching Ball)

- **Right stick:** during the player's turn the live mappings bind only R3 (IA_Battle_SkipTurn);
  outside the player's turn nothing on the right stick. The stick axes are free in this battle.
  Free aim and the mechanic-description scroll were not exercised, so Share + right stick stays.
- **Gustave's Overcharge:** the portrait mechanic widget (WBP_PortraitUniqueMechanic_Overcharge_C)
  reads "3, /10" etc.: the charges shown on screen. Readable as "Charge 3 of 10".
- **Shield, overdrive:** 0 throughout (nothing gave a shield). **Break bar:** not read: the
  fields are 64-bit integers, which the engine layer doesn't read yet (logged -1). Fix needed.
- **Statuses:** none logged; none were applied in this battle as far as the log shows.
- **Skill descriptions** are read from the game's description widget, e.g. "Low Physical [ ] damage.
  5 hits. Critical Hits generate 1 additional Charge". Keyword icons (`<keyword id="Element_Physical"/>`,
  `CriticalHit`, `Gustave_Charges`, `Break`) aren't resolved yet, and separate text pieces run
  together ("Charges 1 hit").

## Prototype status (2026-12-08)

Built: Share + right stick review (fighters left/right, details up/down; keyboard `[` `]`, Page Up/Down).
Lines: name + HP; AP (party); shield if above 0; mechanic widget text through `gauge_words`
(confirmed only for Gustave's Overcharge); one line per active buff by name, or "No status effects".
Not yet: details command (status descriptions), break bar (64-bit fields), enemy HP parity check,
whether every active buff (passives from pictos?) is actually shown on the HUD.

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

## Dynamic buffers (2026-12-08)

The buffer list is rebuilt on every press from what's on screen. While a skill, item or gradient
wheel is open, its active column's cards come first (heading, then the card's description text a
sentence per line), then the fighters. Opening, closing or switching column resets the position.
