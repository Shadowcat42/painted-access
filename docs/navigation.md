# Navigation: routing, traversal moves, sounds and ledge guard

Status (2026-12-23): in use since 2026-12-09, and played in the earlier parts of the game. Sections
are dated, and say where something is still untested or theoretical. This is the mod's only router: the old navmesh guide (point straight when the navmesh gave
nothing) is gone, and the ledge guard is on by default.

## Why

The game's navmesh is built for AI and covers only patches of the player's walkable area
(see AGENTS.md traps). The old guide fell back to pointing straight at the target, which walks
into walls and knew nothing about jumps or drops. Models: The Last of Us Part II (traversal
cues, ledge guard) and Ninja Gaiden 4 (Auto Movement).

## Falls (from the game's Blueprints, read with tools/assetdump)

`BP_FallDetectorComponent` starts timing when the character starts falling. Once the straight-line
distance from where the fall began reaches `KillDistance` (default 1800 cm), or the fall lasts
`KillTime` (default 5 s), it fires `OnKillByFallDetected`. The character's handler calls
`ResetLocationToCheckPoint`: input locked, a 0.35 s fade to black, and a teleport to its saved
`CheckpointLocation`. No death and no HP loss; no other fall damage was found. Because the
distance is a straight line, sideways travel counts: the mod assumes the worst (leaving the edge
at sprint speed), so with its 5 % margin about 14 m straight down already counts as a reset.

**But for the player it's switched off.** The component's own default has `EnableKillDetection`
true, and `OnFallingBegin` starts the timer only when it is. The player character's template
(`ALS_CharacterBP`, the base of `BP_jRPG_Character_World`) sets it false, and no Blueprint read so
far turns it on; in play it read false (Lumière, 2026-12-09). So falls don't reset the player
through this component. The mod reads the switch, and while it's off routes take drops of up to
6 m only (`max_drop_unknown`): what a longer fall does isn't known (kill volumes, a heavy-landing
animation?). A deliberate long fall in play would settle it.

## How it works

| Part | File | What it does |
|---|---|---|
| Jump and drop maths | `src/core/traversal.*` | jump apex and reach from `JumpZVelocity`, gravity and run/sprint speed (reach × 0.85 safety); drop classes: none, ledge, reset (the fall detector would send the player back to a checkpoint, or no floor found) |
| Map and A* | `src/core/navgrid.*` | 2.5D grid of 50 cm columns, up to several floor layers each (bridges). Sampled lazily through a `WorldOracle`, cached per level. Moves: walk, drop, mantle, jump, sprint jump, and links (short jump spot, ladder, rope, grapple point). Resumable A* with a time budget per frame, then string-pulled smoothing. Never uses a drop that resets. |
| Quick way | `src/core/scout.*` | On foot, while a search on new ground is at it: a sweep in 150 cm squares (walking, drops and links, no jumps or climbs), then only a 2.5 m strip along its way in 50 cm squares, 20 m at a time. Guide sets off on the first stretch; `lead_frame` looks at the next ones, and the whole search goes on behind (`g_more`), taken over if it's clearly shorter. A way more than 1.5 times the straight line plus 20 m waits 6 s for a better one. A stretch that isn't there in small squares is gone round, twice at most. Finding nothing means nothing: the whole search decides. The scanner's first look (`quick_frame`) is a survey on the same map. Collision checks to the first direction, offline 2026-12-28, today's search against this: Yellow Harvest 1,460,838 to 213,312 over nine routes; Esquie's Nest 87,796 to 62,099 over two; short world map routes about the same; Lumière's rooftops 16,908 to 10,766 for one, and nothing found for another, where its turns are lost. |
| Ledge guard | `src/core/ledge_guard.*` | TLOU-style: warning cue, stick held back at the edge, let through after `ledge_guard_delay_ms` of continued pushing |
| Game side | `src/ui/nav_route.cpp` | reads the player's movement limits, samples the world with traces (`Probe`), turns the game's traversal actors into links, runs guide / auto-walk / ledge guard, writes `[navprobe]` measurements |
| Input | `src/input/input.cpp` | button injection (timed press / hold) after the mod's own filter; ledge-guard stick block |
| Sounds | `src/audio/` | XAudio2 cue player: pan and pitch; placeholder tones, or files from `sounds/` in the mod's folder |

World sampling: a line trace down per column finds the floor (pawns and floors steeper than
`WalkableFloorZ` skipped), then a capsule fit (0.9 × radius) checks the player stands there; if it
doesn't fit at the cell's centre it is tried 20 cm away from what it touched (or each way along the
axes), so a cell against a wall keeps its floor while a slot narrower than the body still fails.
The map keeps where the body fitted for each floor. A walking step needs the thin lines at knee and
chest height clear and then the same standing capsule moved from where it fits at one end to where
it fits at the other: lines alone let routes through gaps narrower than the character (a crate
beside a low wall, Lumière festival, 2026-12-14). Steps the lines allowed and the body didn't are
logged after each route: `[nav] too narrow for the body: N steps ...` with the first few.
Every trace looks through characters (`ActorsToIgnore`, the level's `Character` actors gathered at
most once a second): the map is remembered until the level changes, and a person standing somewhere
once had been stored as a wall there. NPCs do block the player (their capsule's custom collision
ignores only Visibility and overlaps WorldStatic, BP_jRPG_NPC_Base), so each plan instead adds a cost
(300 a cell, about a 9 m detour to walk through someone) to the cells within 75 cm of where each
character stands at its start, except near the goal.
Grapple points are targeted at their interaction range (where Square works), not their actor
location: BP_GrapplePoint's root is the anchor, its LandingSpot 1.5 m behind it, its range in front.
Walk edges are checked with traces at knee and chest height; jumps with five traces along the arc.
Traces use the collision profile copied from the player's capsule.

Traversal actors become links:

| Actor | From → to | Action |
|---|---|---|
| `BP_ShortJumper_C` | its box → `JumpLandingLocationArrow` | none: walking into the box starts the jump (its begin-overlap event) |
| `BP_GrapplePoint_C` | `InteractionRange` sphere → `LandingSpot` | Square |
| `BP_GPE_Rope_C` | top ↔ bottom prompt locations | Square, then stick up or down while climbing |
| ladder interface `BPI_CustomMoveZone_Ladder_C` | bottom ↔ top enter location | Square, then stick up or down |
| climbing wall, `BP_Holds_C` chain with a single way through | one entry hold's `EnterExitLocation` ↔ the other's | camera turned to face the wall, Square, then the stick towards each next hold; up at a top hold or down at a bottom hold to get off |

See "Climbing walls" below for how walls work and which are linked.

### Guide

Says the move ahead at about 6 m ("in 6 metres, sprint jump across the gap"), and "now" at
1.2 m; a move is said once even if the route is replanned. A direction is said only when it
changes (the first one with the distance: "ahead left, 47 metres"); no reminders of an unchanged
one. The distance is said every 10 m ("40 metres", "30 metres"), and also when it grows by 10 m
(walking away from the route, or a longer route found); the same number is never said twice in a row.
Directions and distances wait while the player is in the air or in a traversal move, and for 0.4 s
after landing, and while the aim is under 2 m away (its bearing swings round there).
All navigation sounds (guide's beacon, words and cues, the ledge guard, explore) follow one rule
(`route::quiet_reason`): quiet with the game window not in front, paused (`IsGamePaused`), in
battle or its start (the mod's battle state, the controller's `IsInBattle` and
`IsInBattleBeginTransition`), in a conversation (the controller's `BP_DialogueSystemComponent`
has an `ActiveDialogue`: set when one starts, cleared after `OnDialogueFinished`, from its script),
in a cutscene (`BP_CinematicSystem.IsPlayingCinematic`, which the game's grapple script checks before
rumbling; the cutscene beeps go by it too, `src/ui/cutscenes.cpp`), or while the game holds the controls (`BP_InputLockComponent.IsMovementInputLocked` on the
controller: its scripts take that lock for the flag, the game menu, shops, the Curator, journals,
full-screen notices, map changes and checkpoint resets). The lock doesn't count in a traversal move:
ropes and grapples take it too. The engine's `IsMoveInputIgnored`, used before, was never true in any
log, and explore sounded all through a visit to a flag (2026-12-19). Sounds stop at once and come back
after 0.3 s of being free (`core::QuietGate`). Everything but the window and that wait is
`route::held_reason`, which also decides when the exploration commands work (docs/input-bindings.md).
In-world lines
(party chatter while walking) aren't conversations and don't silence anything. The log says
"[nav] sounds: quiet, <reason>" and "sounds: playing" when it changes.
Looted chests are left out of the scanner: `GetObjectInteractionState` on the chest (the game's
InteractedObjects record, set by the chest when looted).
With `guide_directions` at `both` or `sound` a tick (the beacon) plays every 1.2 s from the direction of the next route point, pitched
like explore's pings (`core::ping_pitch`): down to 0.7 straight behind, up to 0.1 either way for height (the user's
choice, 2026-12-29). While flying the pitch is height only, up to 0.4 either way.
At `sound` the direction words aren't said. The metres left have a switch of their own (`[speech] say_distance`), as do the
search's progress (`say_search`), "Facing" when the game turns the camera (`say_facing`), the pace (`say_pace`), the world map's
camp and Esquie prompts (`say_ride_camp`) and "Near" a flag (`say_flags`). A line kept quiet by most of these is logged as "not said". No switch, on purpose: moves ("In 5 metres, climb the
ledge"), what's in the way, no way found or any further, arriving, and in the air what to fly over or round. Played 2026-12-31: sound alone, distance off, pace off and facing off; the rest untested.

### Auto-walk

Follows the route. With `auto_moves = true` it does each move: sprints for a sprint jump's run-up (holds R2, or with
the game's press-to-sprint option presses it once, and again afterwards if still sprinting; the
option is read from `GetEnableHoldInputToSprint` at each route's start),
presses Cross at the edge for jumps (or 35 cm past the take-off, or as soon as it starts falling),
up to three Cross presses for a climb, Square at traversal points. With `auto_moves = false` it
stops at the take-off and says the move. Replans every 4 s, when 2.5 m off the route, or at the
end of a partial route. If it hasn't moved 75 cm in 4 s it marks the spot as costly and replans;
the third time it stops and says so. Smoothing keeps straight legs out of marked spots and people (it used
to pull routes back through a stuck spot: three identical tries at a gap by a crate, Lumière
festival, 2026-12-14). Moving the stick cancels it, as before. On arrival it turns
the camera (`SetControlRotation`, pitch kept) to face the target, so pushing forward goes to it
(`[nav] faced the target: yaw N`); a route that bends left the camera wherever it pointed at the
start. Guide doesn't: the player is steering then.

### Walking and running (2026-12-29, played the same day)

The game's Toggle Walk (`WalkAction`: Left Ctrl, L1) switches `DesiredGait` between 0 walking (175 cm/s) and 1 running (350);
letting go of sprint before the character got up to a sprint (`IsSprintRequested` is only set by then) sets it to the pace of
that moment, `Gait`, which standing still is walking. So a tap of sprint on the spot really turns running into walking.
Sprinting (2) says nothing itself: said as "Running", it made a sprint out of walking sound like two changes. `pace_frame` says "Walking" / "Running"
at once (`core::PaceWatch`; a wait of 300 ms felt like lag to the user). It reads the value each
tick (20 ms): `SetDesiredGait` is a plain native function, so no single event marks the change, and scripts call it inside
themselves, past our hook. `OnGaitChanged` passes the hook, but it's the actual pace: it says nothing while standing still
and passes through walking at each start. The character's `WalkAction` event may pass (not checked: the log leaves native
functions out), but it's only the key, not the drops after a sprint or where the game makes the character walk. Autowalk and the jump assist keep it at running and stay quiet;
what still differs when they end is said then. A place where the game itself makes the character walk
(`CharacterMovementDataQueue`) sets the same value, so it's said there too.

### Ledge guard

Exploration only; never in battle, menus, dialogue or auto-walk. Every 30 ms it looks about 1 m
ahead in the stick's direction (or the direction you're moving). At an edge: the edge cue
(an octave lower if the fall would send you back to a checkpoint), and the stick's push towards the edge is removed
so you can still slide along it. Keep pushing for `ledge_guard_delay_ms` (default 2 s) and it lets
you drop; letting go for more than 0.3 s starts the count again. On the keyboard (2026-12-29, not
played) the held movement keys give the direction, and those that push over the edge are let go of in the game, then pressed again
(`hold_back_keys` in `input.cpp`): with two held, both can be, so press only the one along the edge to go along it. Autowalk
holds them all back too. Going over an edge with the guard on logs `[nav] over an edge with the ledge guard on`.

### Commands

| Command | Controller (hold Share) | Keyboard |
|---|---|---|
| Ledge guard on/off | right stick up | F6 |
| Sound glossary (plays each cue with its name) | right stick down | F7 |
| Objective: the game's objective text, and where the nearest story point is (it becomes the target for guide me / autowalk) | D-pad right | F8 |

### Objective

Like TLOU Part II's navigation assistance. Reads the main quest objective the game shows
(`BP_FL_MainQuestHelper_C.GetMainQuestObjectiveText`), then finds the nearest **live** story trigger
zone (`BP_GameActionTriggerZone_C`): one that hasn't fired (`IsBehaviorDone`) and whose condition
holds (`BP_ConditionCheckerComponent.CurrentValue`; no condition counts as live). That zone is
selected as "story point", so guide me and autowalk route to it. Zones that only show a tutorial
(their `GameActionOnOverlap` is a `BP_GameAction_Hint` or `BP_GameAction_DisplayTutorialCard`) are
skipped, and so are zones the save marks done (`BP_Interaction_SerializableComponent.ReadState`):
`IsBehaviorDone` starts false again after loading, and a reloaded save made Spring Meadows'
climbing hint, shown in the earlier session, the nearest "live" zone, behind the player
(2026-12-15). It may be an optional
conversation rather than the objective itself; that's fine (atmosphere). The scanner keeps
listing trigger zones for now, just in case.

### Settings (`[navigation]` in `paintedaccess.ini`)

Only player preferences are settings; how the map and routes work isn't.

| Key | Default | Meaning |
|---|---|---|
| `auto_moves` | `true` | auto-walk does the moves itself; `false`: it stops and tells you what to press |
| `scan_range` | `100` (150 where the file has no such line: from before 2026-12-30) | how far the scanner lists things, metres, 25 to 150 (not marks, used flags, known exits, hidden things, the race's finish or the world map's known entrances) |
| `ledge_guard` | `true` | ledge guard on at start (its command toggles it) |
| `guide_directions` | `both` | guide's direction words: `both`, `speech` or `sound` (the beacon). Replaced `beacon = true/false` after 0.3.0; a file's old `false` is read as `speech` |
| `cue_volume` | `80` | 0–100, 0 = no navigation sounds |
| `directions` | `camera` | direction words: `camera` or `compass` |
| `climb_guide` | `both` | on a climbing wall, each hold's ways on: `both`, `speech`, `sounds` or `off` |

Fixed in code (`nav_route.cpp`, `core::NavSettings`), to revisit after testing: the ledge guard's
2 s hold, the reset-drop warning one octave lower (`kResetPitch`; 0.25 for two), drops under 1 m
counting as steps, and 2 ms of world sampling per frame. An ini written by an older version has
no `[navigation]` section; the defaults apply. Old keys such as `router` are logged as unknown.

## First test session (2026-12-09, Lumière)

What the log showed, and what changed because of it:

- **Routing works.** Guide and walk there reached Florian, the mime, Tom, Maelle, a chest 60 m
  away round buildings, the harbour crowd, Benoit, Eugene and the harbour, all without falling
  back to a straight line. First plans took 0.6-3.6 s; replans 1-70 ms.
- **Traces:** profile `Pawn`, 3-20 µs a line trace, 3-10 µs a capsule fit.
- **Jump:** `JumpZVelocity` 400, gravity 2450 (GravityScale 2.5), but jumps rose 93-99 cm and lasted
  0.63-0.67 s where the maths said 33 cm. Cause (from the Blueprint): `bApplyGravityWhileJumping`
  is false and `JumpMaxHoldTime` is 0.2 s, so a held jump rises at full speed for 0.2 s first.
  The maths now includes the hold (apex 113 cm, 0.667 s, matching the log), and auto-walk holds
  Cross for the whole hold time (it held 0.15 s before).
- **Climbs:** six auto-walk climbs at 188-197 cm all failed (`the ledge wasn't climbed`). The
  mantle check is C++, not readable. (Settled later the same day: see "Climbing" below.)
- **Start failures:** `route failed in 0 ms, 0 expansions` when the player stood next to a prop
  or wall (their own 50 cm column had no room for the capsule). The start now falls back to the
  nearest column within 1 m whose floor is within a step.
- **Long searches:** a chest 120 m away and 10 m up searched for 62 s (730,000 world queries)
  before a partial route, silently. Searches now stop at 15 s with the best route so far, and
  say "Still looking for a way" after 2 s with no route yet. The story point 25 m up (near the
  grapple points) never produced a route line at all before being cancelled.
- **Level probe** ran while the level was still loading (traces hit nothing, the player fell for
  7 s). It now waits until the player has stood on the ground for 2 s, and also logs the fall
  detector's raw values (`KillDistance` read as 0 that time; to check).
- **Objective:** read "Prepare for the Expedition."; 15 of 23 zones live. The nearest was up
  near the grapple points, so some live zones aren't the next story beat. To refine.
- **Not exercised:** ledge guard (no drop warnings logged), short-jump spots (none in this part
  of Lumière), grapple points, sprint jumps.

Second session (fresh save, same day):

- **Walked into a wall:** a chest route planned a 2.8 m sprint jump between two floors at the same
  height (6855) across something with no floor in it. The jump check used thin lines, which can
  slip between railing bars. It now sweeps the character's capsule along the jump's real path.
  (What the obstacle was isn't known; a railing fits.) Guide mode never noticed being stuck and
  replanned the same jump every 4 s for 3 minutes.
- **False arrival:** a chest on a ledge 3.4 m above the floor "arrived" with the player standing
  underneath: the check measured from the body's middle with 3 m of slack. It now measures from
  the feet (-1 m to +2 m), and a partial route that ends under or over its target says so
  ("Can't find a way any further, it's 3 metres above"). The route couldn't find a way onto
  that ledge: see "Climbing" below.
- **Search times:** a route over ground already mapped takes milliseconds. Slow ones are mapping
  new ground (each column and edge is a trace; 123,000 of them took 10.7 s at 2 ms a frame) or
  have no full route, so the search goes through everything in range before settling (1-2 s
  each time, repeated every 4 s). Changes: partial routes aren't replanned on the timer; the
  search gets 6 ms a frame while there's no route yet (2 ms after); and the search is weighted
  towards the target (1.3; on a test map with six staggered walls, 21% fewer traces for a route
  0.3% longer).
- **Jumps measured:** every jump rose 99 cm above the standing height and lasted 0.667 s, as the
  held-jump maths says (apex 113 cm above the feet; the 13 cm difference is where the standing
  height is measured). Sprint jumps left at 608-720 cm/s and went 4.2-4.4 m; the planner's
  sprint reach is 3.4 m, so it's on the safe side. No full-speed run jump was measured.
- **Auto-walk's jumps "failed" by going too far:** sprint jumps planned across 2.5 m flew 4.2-4.4 m
  and landed fine on the same level, but the landing had to be within 1.5 m of the planned spot.
  A landing at the right height, level with or past the planned spot along the jump, now counts.
  And after a failed move auto-walk holds still until the new route is in: it had carried on
  along the old route and pressed the jump again 4.9 m past the take-off.

## Test checklist (for the first session in game)

The probes run once per level by themselves. Each item names the log line that settles it
(`paintedaccess.log` in the game folder). The ledge guard is on by default: if it gets in the way
before it's tuned, F6 (hold Share + right stick up) turns it off.

1. **Traces work at all.** `[navprobe] traces available with profile <name>`. If `UNAVAILABLE`,
   or the profile isn't the player's (expected something like `Pawn` / `ALS_Character`), routing
   can't work: fix `engine::Tracer` first.
2. **Trace cost.** `[navprobe] 50 line traces N us ..., 20 capsule fits N us (k fit where the player stands)`.
   Want under ~20 µs a trace. The capsule fit should succeed where the player stands; if it
   doesn't, the fit radius or the floor offset is wrong and every column will look blocked.
3. **Movement limits.** `[navprobe] level <map>: ...` lists step height, walkable floor, jump
   velocity, gravity, run/sprint speed, mantle range, capsule and kill distance. Check none is 0
   or the built-in default (that means a field wasn't read).
4. **Jump maths.** Jump a few times walking and sprinting: `[navprobe] air: D cm flat, +H cm height, rose R, T ms, take-off speed S`.
   Compare with `jump_reach` (rose should match the apex). Sprint is R2 held by default (the
   user confirmed; the game also has a press option). Check `sprint held` shows on sprinting
   jumps, and that a press-to-sprint run-up works (`[nav] sprint: pressed to start`, then
   `pressed to end` or `had already ended`).
5. **Traversal actors.** `[navprobe]` lists each traversal class and interface with counts, and
   `[nav] N traversal links in this level` with each link. Check ladders' enter locations are
   readable (`[nav] ladder ... enter locations not readable` means the interface call failed).
6. **Routing.** Guide to a target in Lumière's opening (where the navmesh failed) and to an
   obstacle previously circled by hand. `[nav] route found in N ms, E expansions, Q world queries, C columns mapped`.
   `partial` / `failed` and the reason; look for frame stalls (`over 4 ms` lines). If no way is found
   it says "No way found yet; pointing straight at it." and keeps replanning as the map grows;
   if traces don't work at all (`[nav] collision traces unavailable`), it can only point straight.
7. **Short-jump spots.** Auto-walk across one: `[nav] short jump: walking in at N cm from its box's middle`,
   then the jump should start by itself (the Blueprint starts it on overlap; no button).
8. **Ladder, rope, grapple.** `[nav] <move>: interact pressed at N cm from its start`, then
   whether the climb finishes. Tells whether Square starts them and whether the grapple's range
   is the sphere's radius.
9. **Jumps and climbs.** `[nav] jump: jump pressed N cm past take-off, speed S`,
   `mantle: jump pressed (n), N cm up to go`, and any `move <m> failed: <why>`.
10. **Stuck recovery.** `[nav] auto-walk made no progress; N cm left (stuck k)`.
11. **Falls.** Settled from the Blueprints (see Falls above). Optional check: walk off something
    high, `[navprobe] fall detector: killed by a fall at x y z`, then the fade and reset.
12. **Ledge guard.** Walk at a known drop:
    `[nav] ledge guard: drop N cm (ledge|checkpoint reset) ahead`, the cue, the 2 s hold, then the drop.
    Check it doesn't fire at stairs, slopes or low walls.
13. **Sounds.** F7 (hold Share + right stick down) plays the glossary. Check pan and pitch, and
    that a `sounds/edge.wav` override is picked up.

14. **Objective.** F8 (hold Share + right stick right): `[nav] objective: "<text>"; L of N story zones live`,
    then up to 12 live zones with distances. Check the text is what the screen shows (parity), that
    `unreadable` doesn't appear, and whether the live zones are the story's next beats or also
    already-used and ambient ones. Then guide to the story point and see what it starts.

## Crouching (from the game's Blueprints and level data, 2026-12-16)

The game crouches the player only inside `BP_GPE_StanceVolume` boxes ("you will crouch
automatically"): on entering its `Box`, its script calls `Crouch()` (the capsule shrinks to the
movement component's `CrouchedHalfHeight`) and turns off two capabilities (4 and 1, unnamed in the
script; jump and sprint is a guess); on leaving, `UnCrouch()`. `ForcedStance` defaults to crouching
(`NewEnumerator1`). Spring Meadows has two, Lumiere one.

Before this, guide stopped at the edge of Spring Meadows' crawl space twice (route partial ending at
-2875 4625, the box centred at -2752 4805): the planner's floor check wanted room to stand. Now the
mod reads the boxes with the traversal links (`[nav] N crouch zones, crouched half height H`, each
zone logged), and inside one the floor check and the walking step check use the crouched height
(`core::CrouchZone`, `WorldOracle::crouch_half_height`; tested). The ground round a zone is
mapped again when it loads in or goes. Explore's wall hum ignores chest-height hits inside a crouch box, so a low opening there
doesn't hum as a wall; the knee line still finds the passage's walls. Jumps and drops still use the
standing body.

## Climbing walls (from the game's Blueprints and level data, 2026-12-15)

Spring Meadows' way up to the Indigo Tree is a climbing wall: two handholds up a rock face, at
(8737, -6788, 931) and (8842, -6812, 1171). The map didn't know walls, so every route ended on the
rocks below an invisible wall along the ridge.

**How the game climbs** (`BP_ClimbingComponent`, `BP_Holds`, read with `tools/assetdump`):

- A wall is a set of `BP_Holds` actors, each listing its neighbours (`LinkedHolds`). Holds marked
  `IsBottomHold` or `IsTopHold` are where you get on and off; each has an `EnterExitLocation`, the
  spot you stand on, and an `InteractionTrigger_Sphere` that registers it with the interaction
  system (`InteractorActor` is set while the player is in it). Square starts the climb
  (`OnInteractionRequested` → `StartClimbing`).
- The component's `CurrentState`: 0 not climbing, 1 getting on, 2 on a hold, 3 moving between
  holds, 4 snapping, 5 getting off. In state 2 the stick (past 0.8) picks the linked hold that
  best matches it, judged on the camera's plane (`CheckMoveToNextClimbingElement`,
  `EvaluatePossibleHold`). Pushing up at a top hold, or down at a bottom hold (both past 0.7),
  gets off at its `EnterExitLocation`. You can only move to the current hold's `LinkedHolds`.
- A hold's rotation faces into the wall; the climber takes it on getting off.

**All 55 walls in the game** (`tools/assetdump/climb_survey.py` over every level piece with
holds; links in the data all go both ways):

- 40 are one bottom and one top hold with a single chain between, 2–22 m tall.
- 12 have two bottom holds and no top, 1.4–6 m of height across 4–8 holds: crossings, got on
  at one end and off at the other (inferred from their shape, not seen in play).
- 3 fork: Frozen Heart (two starts merging, 12 holds), and two at Gestral Beach (one with two
  tops; a 45 m grid of 38 holds with three bottoms, the optional climbing challenge).
- No dead ends.

**What the mod does:**

- Walls with a single way through (a chain, no hold with more than two links, its two ends its
  only entry holds) become links both ways, from one end's `EnterExitLocation` to the other's.
  A wall got on in the middle, at a bottom hold with both ways on going up, is two climbs (only Gestral Beach's race has one).
  The log says `N climbing-wall handholds loaded; M walls with a single way through`.
- Autowalk walks into the entry hold's trigger, turns the camera to the hold's yaw (facing the
  wall), presses Square, then on each hold points the stick at the next one on screen, and at
  the last pushes up or down to get off. It stops if it ends up on a hold that isn't the wall's
  or stays on one hold 4 s, and says climbing is yours.
- On any wall, whenever you settle on a new hold and autowalk isn't climbing: the ways on, by
  where the linked holds are on screen ("up, up right"), then "push up to get off" at a top hold
  or "push down to get off" at a bottom one. As sounds: one knock per way, a quarter second apart,
  panned left or right and higher for up; then the traversal sound, higher for getting off at the
  top, lower at the bottom. `climb_guide` picks words, sounds, both or neither.
- The scanner lists each wall's entry holds as "climbing wall", top or bottom end, pointing at
  where you stand to get on.
- Walls that fork aren't linked: routes go round them or stop short, and you climb them with the
  guidance.

**Not yet seen in play** (log lines to check):

- That the holds are loaded when the map reads them (`... handholds loaded`, and a `climb` link
  in the link list at Spring Meadows).
- That Square at the bottom starts the climb (`climb: interact pressed`, then `climb: hold 1 of 2`).
- That the stick on screen moves to the hold autowalk meant: the game turns the stick into a
  direction through the hold's and the camera's frames, and the mod assumes the camera faces the
  wall. `climb: stalled on hold` means it didn't.
- That getting on works from a top hold (links go both ways).
- Where getting off puts you, against the link's end (the route moves on when you're within
  1.2 m of it).

## Dead ends (2026-12-15)

At Spring Meadows a partial route ended where the player stood, and guide searched again every
0.6 s for as long as they stayed: reaching a partial route's end was a reason to search, and each
search found the same end. Now the spot is remembered (`the route can't get any closer from
here; searching again once you or the target move 2 m`), and the end of a partial route triggers
a search only once the player is 2 m (or 1.5 m in height) from it, or the target 2 m from where it
was.

The same log showed far targets aren't held back by range: the search range already grows with
the distance (up to 200 m), and an 83 m zone's searches ended in 0.6 s after every reachable spot
(about 9,500), well inside it. That area was closed off, most likely behind the same climbing wall.

## Where a partial route ends (2026-12-17)

When no full route is found, the route ends at the reached spot closest to the target. That was
measured flat, so for Spring Meadows' Chest Regular12 (level with the player, in a pocket closed
by a painted boulder: see below) it picked the ground 20 m below the
chest, 6 m across, and led the player back down the climbing wall. Closeness now counts height
beyond the goal's tolerance (2.5 m) twice: `Planner::closeness` in core/navgrid.cpp. The search's
heuristic is unchanged (flat).

### Floors under ledges, and searches that run out of time (2026-12-19)

Spring Meadows' Chest Regular8 (-51894 13841 3020) is on a ledge at 2995, reached only by the second
rope (-50199 16696) and a 45 m walk round the back of the tree. Routes ended on the tree root under it
(2781): the planner took any floor within 2.5 m in height, "arrived" only within 2 m above the feet.

- `PlanRequest::set_target` gives the planner the same limits as "arrived" (`kReachAbove`,
  `kReachBelow`), less 10 cm.
- A search stopped at 15 s goes on (`g_more`, 4 ms per 20 ms) while its partial route is followed. When it
  finds the way, the route is planned again from where the player is. If the best spot so far is where
  the player already stands, the first search runs on, up to 60 s.
- At the end of a partial route the player waits for the next search. Pushing towards the target counted
  as stuck after 4 s and began the search again each time.
- A timed check that comes back after the player moved 3 m is dropped, not followed from its old start.
- Stopping (command, stick, menu) ends both searches. The stick check comes before the wait for a
  route, which used to clear the push.

Tested outside the game with the real planner on the level's own collision
(`assets/levels/springmeadows-chest8/sim`): it finds the same route as the game's log (4036 expansions
against 3944). With the new limits the rope route takes 10,827 expansions from under the chest and
25,939 from the second flag's side, about 9 s and 22 s at the logged speed. The collision mesh differs from the
drawn one: the tree's root is 1.3-1.6 m lower. `sim/build.py` reads the cooked one. Untested in game.

### Tight corners on steps (2026-12-19)

Before Spring Meadows' second flag, auto-walk slipped off a rock at (-49740 7990) every 4 s until
stopped. Rebuilt from the level (rock triangles and landscape, `assets/levels/springmeadows-flag2-step`,
`run2.py`; heights agree with the mod's traces): the rock's edge is 30-45 cm above the ground only
between y 7912 and 7980, and higher on both sides. The route crossed it at 36 cm, but waypoints
counted as reached from 75 cm, so it was crossed at 61 cm (the game walks up 45).

- `core::tight_corner` / `walk_reached`: a turn over 20 degrees between walking legs, one of them
  under 1.5 m and one rising or falling 10 cm or more, is walked to 12 cm (guide: 40 cm).
- `core::walk_aim`: on the legs either side of one, auto-walk steers back onto the planned line. The
  12 cm alone still met the edge where it's 49 cm (the unit test uses the real route and edge).
- Held up = not 2 m away after 4 s. Falling no longer restarts that clock (each slip did). The first
  time, with a standable step ahead, auto-walk jumps; then it looks for another way, then stops.
- Guide says "jump up the step" when held up at one over the step height.

- Buried ground (`core::buried`): a walkable surface up to a step + 5 cm below one the body stands on is no
  floor. The body check begins a step up and passed over the upper one, so a route below Stone Wave Cliffs ran
  over landscape at 1464 under a rock whose top is at 1508 (2026-12-28).

Not known: why the player slid back about 48 cm instead of stopping at the edge. The low part is
about as wide as the body, so the jump may still be needed. Untested in game.

### Beaten enemies (2026-12-19)

The scanner leaves out hidden actors (`bHidden`), except exits. When a group is beaten, the game doesn't remove it:
`OnEnemyBattleStateLoaded(true)` in `BP_jRPG_Enemy_World_Base_Seamless` hides the actor and turns
its collision off, also when a save loads with it beaten. Called with false (a group that comes
back after a rest), it shows the actor again, so it's listed again. Untested in game.

### Anything usable (2026-12-19)

The scanner sorts actors by base class (`category_of`). Anything else with the interaction interface
`BPI_Interaction_C` joins Objects on its first sighting (`learn_usable`), named from its class.
`assetdump grep BPI_Interaction_C` over Gameplay, LevelTools, jRPGTemplate, Meshes, Levels and
Narrative Blueprints finds 12 direct users: the classes already known, the world map's bridges and
entrances, the smashable props (left out of the scanner) and `BP_GPE_InteractibleMovingPlatform`,
which was the one missing. Things used without the interface, such as boulders to shoot, still need
adding by hand.

### Scanner clutter (2026-12-19)

From a log of the first camp: 50 items, nearly all hidden characters (`Level_Camp_Main` places every
companion and every later scene; condition checkers show them). Hidden actors are now left out and
logged once as `hidden, left out`. Enemies sharing an `EnemyGroupReference` and the same names are one
entry: the nearest, or the one already picked. Camp itself is a level of its own, reached from
anywhere on the world map: nothing marks it there, in the world or on the map screen.

"On the world map" is `route::on_world_map` (the controller's class). `bIsWorldMapPawn` is always
false in play: `BP_jRPG_Character_World`'s BeginPlay clears it.

### Doors (2026-12-20)

`src/ui/doors.cpp`, read from the scripts (assets/doors, k/*.txt decompiled; placements in
assets/doors/manor and all); untested in game.

- **Hand doors** (`BP_GPE_ManorInsideDoor`, the manor's doors and wardrobes): open once, for good
  (`GetObjectInteractionState`). From inside `Box_Overlapping`, on one side, interact only plays a
  locked sound. The prompt shows on both sides, so "locked" is said only once tried. The call itself
  doesn't pass the hook: the button press is watched (`interact_watch_frame`) and the box asked.
- **Worked doors** (`BP_GPE_DoubleDoors_Base`, `BP_GPE_Portcullis`, `BP_GPE_ChromaDoor`): open while
  their `BP_GPE_InternalActivationComponent` `IsActivated`.
- `BP_GPE_Portcullis` also moves bookcases, an altar and statues' swords. Only the `SM_Grid_` grilles
  are listed, as "Gate"; the rest would give a secret away, and say "Something moved" within 10 m.
  Grilles in one place are one gate ("partly open" while some are shut).
- **Switches** (`BP_InteractionObject_Lever`): in the manor a pan, a bust, a candlestick, ornaments
  and a book. Named by their model (`strings::switch_meshes`); `HasActivatedGPEs` is "used".
- **Fake walls** (the manor): checked in play by the user (reported 2026-12-25): guide's routes go through them as if
  they weren't there. Whether that gives a secret away is the user's to decide.
  The one looked at in the data (Manor_Main_WP, about 809 8781 1580, upper landing) is a painting: two planes, 2.6 by
  2.7 m, that ignore `Pawn`, in an `SM_Frame_B` like the others. Its picture (`MI_Painting_Levels_H_E`) also hangs in
  two other places, so nothing in the picture, frame or its lamp marks it (20 of 112 frames have a lamp near). No prompt, sound
  or effect was found within 6 m. Low wood panelling runs across under it, so it takes a jump or mantle.
- **Giant Bell Alley's bell** (`BP_GPE_MovingBell`): scenery, from its script and settings (2026-12-25). Bell and clapper
  have no collision, so it can't block or hit anything. It swings, and rings after one to three swings until the
  Sakapatate there (`LD_BattleSakapatate`) has been fought; then it only swings.
- The end of a door's timeline passes the hook: the ground is mapped afresh and the state said.
- **Siege doors** (`BP_GPE_SiegeDoor`, 2026-12-21, theoretical: not tried in the game): two in the Forgotten
  Battlefield, 9.4 m apart, listed as one door; one in the Monolith's climb. Each swings 90 degrees on a
  side hinge over its `Timeline` or `TimelineReverse`, whose end maps the ground afresh and says the state.
  No `Move::Door` links: their bounds take in gears and tower walls. What opens them isn't known: no other
  object in the two levels names them (searched), nor does anything in Cinematics, Gameplay or Narrative.
- Left out: the doors that are level changes.
- **Ways through** (`doors::ways`): each door that isn't open gives links (`Move::Door`) 1.3 m either
  side. A hand door is a real link from the side it opens from, and a `shut` one back. Worked doors
  are `shut` both ways. Routes never take a shut link; only a survey looks past it. One manor door
  has its box over the doorway itself and gets no link.
- Auto-walk at a door: walks up until the game offers the door, presses Square, waits 2 s from the
  moment it counts as open, then plans again through the gap.

### Rides (2026-12-21, theoretical)

**Theoretical**: built from the game's scripts and level data alone. No ride has been taken with it in the game.

Platforms the player rides (`BP_GPE_InteractibleMovingPlatform`), read from the scripts and level data
(assets/rides, k/*.txt decompiled). Two elevators in Clea's Flying House, five hot-air balloons in the
Reacher, three locomotives in Verso's Drafts, five jellyfish (`BP_GPE_Jellyfish`, a child class) in Sirene.

- **The script**: interact within `InteractionRange` (100 cm; 144 on a balloon) → the player is attached to
  the platform (`AttachPlayerToPlatform`), movement off → it runs its `MovingSpline` to the other end (6 s
  for an elevator, 15-50 s for the rest) → the player is let go. It goes back the same way. A locomotive
  can't be used again until the player is 2.5 or 9 m away and it has turned round.
- **Link** (`Move::Ride`): from the end the platform is at to the other, only while the game says it can be
  used (`IsInteractionAvailable`). Its radius is the button's reach and 50 cm more: on a jellyfish the
  dancer in the middle leaves a ring 86-131 cm out to stand in, narrower than the map's columns.
- **Calling one**: a free-aim shot sends a jellyfish to the end of its track nearer the player
  (`GetDestinationForAimTarget`). A shot reaches 180 m (`AimReach`) and the ends of all five tracks are over
  200 m apart, so routes don't count on it. The others have no such thing in their scripts. `InitSpline`
  (a first hop after a shot) is on for none of the five.
- **Being aboard** is being attached to one (`Me::ride`), and counts as a move of the game's, like a ladder.
- **Its end** (`ride_frame`), whether guide, autowalk or the player began it: the ground at both ends is
  mapped again and the route planned from there. An elevator's invisible walls stay up until its barriers
  are down, so that's waited for (10 s at most).
- **Far ends**: some rides end over 400 m away, where the ground isn't loaded. A route to something there
  is a partial one that ends with the ride, and is planned again on arrival.

### What can be walked to: the survey (2026-12-20)

The manor lists some twenty chests on a first visit and two can be reached. The scanner sorted by
straight distance, so the player tried one after another and never picked the reachable ones.

- `PlanRequest::survey`: a search with no goal. It goes everywhere, nearest first, and then past shut
  doors (`kCostShut`), noting the first one on the way. `Planner::reached(spot, radius, height)`
  answers from it; `exhausted()` says it saw everything rather than stopping at 160 m or 60,000 places.
- **Reading the links** (`keep_map`, every 10 s) asks for about a dozen classes, most of them not loaded in any one level.
  `engine::find_class` used to walk every object for each of those, comparing names as text, again every 60 s, all in
  one tick: 0.2 to 0.6 s with the game standing still, once a minute, not in battles but as one ended (2026-12-25). Now
  `core::ClassIndex` lists the loaded classes, and `engine::classes_frame` keeps it current: 1 ms in 10 out of the
  mapping's share, telling a class by its own class's pointer, then 2 s of rest. A class asked for the first time and
  not in the list still gets one full walk at once. Log: `looked for class`, `the background look for new classes`,
  `reading the level's links took` (a new longest). Not tried in the game yet.
- `survey_frame` runs it while no route is being searched for: 4 ms (2 until 2026-12-25), at most every 10 ms. It starts
  again when the ground changes, a link appears or goes, the player is 5 m (or 2 m of height) from
  where it began, or they stand somewhere it didn't reach. The last finished one keeps answering, but
  "no way" is only said while nothing has changed since.
- **The world map too** (2026-12-21; the user reports it works, 2026-12-22). It was left out, so standing there
  mapped nothing, and each search began from bare ground: an entrance 45 m off with a long way round
  took the full 15 s (12,435 columns; 67 world queries per ms against 183 in The Small Bourgeon). Once
  mapped, the same route took 0.4 s. Standing still there it gets 4 ms a frame. At that log's pace,
  the 60,000 places should take about two minutes; a new visit starts over.
- **Big enemies**: a target's height is its body's middle, and a route has to end within 1.9 m under
  it. A Luster's is 1.93 m up, so no floor under it counted and three searches (15, 15 and 8 s) went
  through everything in range. `at_person_height` lowers bodies taller than a person's.
- **People behind something, and wide ones** (2026-12-25, not tried in the game yet): a route had to end within 150 cm of a character's
  middle. Limonsol sits behind a table with an invisible wall in front (a generated box at -1023 1352), so nobody gets
  nearer than 199: two guides, 21 s and 7 s, ended in "no way" on open ground, and the scanner had them after everyone
  reachable. The game offers to talk once the player overlaps the person's `InteractionRange` sphere (200 cm for most; set from
  `InteractionRadius`), so a route to someone may end where the two touch (`core::talk_radius`), and where that sphere is off
  to one side it's the goal. Others by both bodies' width (`core::reach_radius`): the widest gestrals are 220 cm in radius.
  In that log the game offered it from 387 cm.
- `reach_of`: Yes (with the walking cost), Unknown, Shut (with the door), No. The scanner sorts by
  that, then by walking cost or distance. Nothing is hidden: the map can be wrong. Guide and
  autowalk say what's in the way first; asked again within 15 s they go as far as they can.
- **Not known yet** (2026-12-27; played the same day on Lumière's rooftops, where it worked): sorted by `core::unsettled_order`, the distance across plus three times the
  height beyond 3 m; by distance across alone, the street 20 m under Lumière's rooftops was mixed in with the grapple points.
  Not while flying or on the world map. Checked on an offline copy (`assets/levels/lumiere`, `sim.exe scan x y z name`):
  from five grapple landings the nearest grapple points come first once the survey has got to them. The copy lacks the opening garden's floor.
  Known and left as it is: the last finished survey still answers after a scene or a descent, so on the street after Sophie's scene
  grapple points 91 and 118 m off came before things 3 m away, for about ten seconds.
- **Walked ground is proof** (`NavGrid::add_trail`): each 50 cm step the player makes on the ground is
  a way both ways, whatever the traces say, kept until the level changes. Not on things that move. A
  gate that shuts drops the steps within 2.5 m. Walking where the survey saw no way is logged with
  what the floor check meets there ("walking where the survey found no way").
- Offline check: the manor rebuilt from the game's files, surveyed from the entrance, gives the same
  reachable chests as a full search for each. Not measured in the game: how long a survey takes, and
  what it makes of parts of a level that haven't streamed in (empty columns are asked again every 30 s
  and when links change).
- The record room was never cut off, though its routes ended at the crawl passage: the target was a
  floor below, and that was the nearest spot to it. A search from inside the room and one from the
  kitchen both covered 10,505 places (log, 2026-12-20). The offline manor gives 10,435.
- Two crouching flaws found on the way, by reading: while the player crouched, their crouched size was
  taken for the standing one (`standing_half_height`), and the room check asked 112 cm for a 106 cm
  body (that passage has about 115). `core::body_check` now sizes the check in one place.

- **After a warp** (2026-12-25, not tried in the game yet): the survey under way and the last finished one are dropped and a new one begins
  where the player is (`core::WarpWatch`; log: "moved without walking"). Golgra took the player from her house to the
  arena, 73 m, during a survey that ran for 214 s, and until a new one was well on its way, people 58 to 147 m away came
  before Limonsol at 18 m. Until the new one gets anywhere the list goes by straight distance.

### A second look at known ground (2026-12-29, not tried in the game yet)

Surveys on ground already mapped still took 74 to 125 s at Stone Wave Cliffs. Offline, the same survey made twice asked the
world 64 to 76% as much the second time, nearly all of it `limit_jumps` and `pillar_hops` feeling for rims 10 cm at a time.
Those tries are now kept in the map (`NavGrid::Try`), and one try's rims are felt for once, not twice. Same places at the same
cost, collision checks (12,000 places at most, 60 m; `assets/levels/twice.inc`):

| Copy | First, before | First, now | Second, before | Second, now |
|---|---|---|---|---|
| Esquie's Nest | 1,623,106 | 1,188,011 | 1,227,945 | 61,481 |
| Yellow Harvest | 2,599,328 | 1,834,493 | 1,897,353 | 47,390 |
| Stone Wave Cliffs | 1,409,099 | 1,092,628 | 895,254 | 30,981 |

A try is dropped when a column changes in its 10 m block or one next to it, when the movement limits change, and when ground
loads where a column was empty. Log: "the survey's time" after each survey; "listing 9 patches" once a level, which times what
comparing a map kept on disk would cost.

### Keeping the map true (2026-12-20, not tried in the game yet)

After the Curator's training the manor's exit was "no way found" from 5 metres: an invisible wall in
front of it belongs to a data layer the game takes out then, and the map still had it. The game opens
ways by swapping data layers, by things moving or breaking, and by hiding things for a battle; no one
event covers them, so:

- **What's in the way is remembered** (`g_things`): every actor a trace met, with the columns it was met
  for. `things_frame` asks up to 200 of them a tick whether they still exist, collide, and (breakables)
  aren't `IsDestroyed`. The columns of one that went are mapped again (`NavGrid::forget_columns`)
  once the player is within 50 m: far off it may just have unloaded. An actor whose component alone
  stops colliding isn't noticed; doors, cages and jellyfish platforms do that and are hooked.
- **New things** can't be noticed that way: `OnDataLayerStateChanged` (the loading component's script)
  maps everything afresh 2 s after the last one, walked ground included.
- **Guide and autowalk don't refuse on the survey's word alone**: the ground within 3 m of the player and
  5 m of the target is mapped again and a full search made; only if that fails too do they say why not.
- `forget_near` and `forget_columns` drop only the steps and jumps that start near the change. They used to
  drop every one in the level, which is most of the cost of mapping it.
- While a survey runs, "no way" and "behind a door" are said once the open ground is done
  (`Planner::open_seen`): about 10,400 of the manor's 36,300 places.
- **Distances are from the player**: the survey starts again after 5 m, and its walking distance is used
  only within 6 m (2 m up or down) of where it began; otherwise the straight distance, and no "to walk". An
  older survey says only yes or no. Worked back from a survey begun far off (`measure_from`, now gone), a
  chest 12 m off was 13th, after a door 48 m off, and 105 m came out as 267 m to walk in Flying Waters.
- **"No way" in levels bigger than the survey's 160 m range** (`Planner::rules_out`): not reached, and over
  30 m inside the range, is no way. Before, a survey that stopped at its range never counted as seeing all,
  so a climbing wall 4 m off that it couldn't reach was "not known" and listed after a chest 125 m off. A
  way that leaves the range and comes back is missed.
- Offline manor, open ground only: first survey 373,089 traces; again with nothing changed 271; with 5 m
  round a point forgotten 16,064 and 19,444, and the same chests reachable each time. Distances worked back from 20-100 m
  off the survey's start came out 34 for 33, 56 for 48, 90 for 83, 96 for 66, 74 for 86. These are no longer used (above).
- Log lines: "N things gone since last time", "a part of the level changed", "the open ground seen in",
  "looking again here and there" then "still no way" or "there is a way now".

### Flying Waters' climbs, drops and grapples (2026-12-20)

Checked offline on a copy of Flying Waters (`assets/levels/flyingwaters`, `sim.exe 30 t1.txt`), rebuilt wider
for the second climbing wall, the grapple island and the Intact Mine's pillars. Climbable meshes go in as
the Climbable channel, as in the game.
- **Jump and climb** (`Planner::jump_climb`): across a gap onto a ledge above a jump's height (apex - 20) and
  within `climb_max`, when its top is climbable: the game's in-air mantle grabs it. Reach is to the ledge's
  face, the body's radius short, from the take-off edge, the feet no lower than `air_mantle_max` below the
  top. The second wall: a pillar 1.4 m up, across a 1.5 m pit 1.5 m deep. `try_jump` used to stop at the
  pit's bottom, as a jump down, and never saw the pillar; past a jump down it now still looks for a ledge.
  The waypoint carries `climb`; autowalk waits while the game lifts the body. Offline: found (30 places).
- **Long drops**: `MoveLimits::falls_reset` is false when `EnableKillDetection` is off, which it is in every
  level's log so far; drops then have no height limit. Before, an unknown kill distance limited drops to 6 m,
  and the survey from the grapple island ended there ("all there is", 424 places). Offline: found.
- **Grapple range**: the game offers a grapple once the capsule touches its sphere: the sphere's scaled
  radius plus the capsule's, less 20 cm. It was 80% of the sphere: the player grappled from 2.55 m.
- **Log**: each exploration prompt as it comes up, with where the feet are and whether in the air
  (`prompt "Climb" at x y z, in the air`), to check the climbs' reach against.
- **The Intact Mine's pillars: found offline** (from the Démineur and from under the chest): sprint jumps
  along the columns, across their platform, a sprint jump down onto the rocks, two pillars, a drop onto the
  chest's platform. The walkthrough's stepping stones, central platform, running jump and pillars. In the
  game it went to under the chest: it never looked as far as the jump onto the rocks, and measured it by
  the cells' centres. Then, with those fixed, it still found nothing in the game (17,573 places searched)
  while the copy found the way: the copy lacked the Démineur's mine balls, and took off from a rock that a
  ball covers in the game. With the balls in, the copy failed the same way (17,564 places): every hop off a
  column's top needed a sprint, and a sprint jump needed a fixed 2 m (4 cells) of run-up behind its
  take-off cell, more than a 2.7 m top gives. Three fixes, for every jump:
  - Running jumps go by the run-up there's room for (`runup_room`: straight back from the take-off at its
    height, to the far edge) and the speed the game's ground acceleration reaches over it
    (`MoveLimits::ground_accel`: ALS's `ResponsiveMovement_Default` curve, 2500 cm/s^2 up to running,
    easing to 500 at a sprint; ALS uses it on the ground in place of MaxAcceleration, whose 600 holds in the
    air). A full sprint takes about 2.9 m from standing; 530 cm/s under 1 m. The jump needs the speed
    `jump_speed_for` gives (jump_reach's inverse, margin included). Where the room is short of a full
    sprint's, the waypoint keeps how far back to start: the run the needed speed takes, less the 25 cm
    autowalk runs on past the take-off (`Waypoint::runup`). Autowalk goes back to that point, on the
    jump's line (within 40 cm of it), then sprints; guide says "back up 1 metre, then sprint jump...".
    The flight check uses the speed a run 90 cm longer gives: in play 98 + 24 cm of run left at 592 cm/s
    and 117 + 39 cm at 622, against 575 and 610 from the curve, which bears the curve out. Backing up
    more than needed sent a jump past a column 1.8 m long that way.
  - After the flight, the floor must also go on for the slide to a stop (`stop_distance`,
    `MoveLimits::ground_brake`: the curve's Y braking plus its Z ground friction times the speed, as
    the player's movement component sets BrakingFrictionFactor 1; about 40 cm from 620 cm/s). Autowalk
    lets go of the stick for up to 0.7 s on landing a running jump, until below 150 cm/s.
- **Climbing walls** start only once the player is in the wall's trigger (InteractorActor) or the game
  offers it (ActiveInteraction): never on distance alone. Autowalk walks to the start point, then on
  towards the hold. Within 90 cm of the start point but outside the trigger, all 13 presses at the
  first wall failed and autowalk gave up; the one pressed in the trigger worked. The ledge guard lets the player on at such a take-off when heading within 50
    degrees of the landing: in play it held the stick there, and both jumps went from standing still.
  - `try_jump` looks as far as a sprint jump reaches down onto the lowest landing allowed (`max_jump_drop`),
    not on level ground: 1 m down, a sprint jump goes 5 m, past the 4.5 m looked at.
  - A landing out of reach by the cells' centres but within a cell of it is measured: the edges found 10 cm
    at a time, less the floor check's inset (0.9 r - 20 cm) at each, less radius - PerchRadiusThreshold
    (ALS sets 20; read from the movement component) that the body may stand over an edge, plus
    `takeoff_early` (30 cm: autowalk presses jump once the floor ends that close ahead; it was 45).
    The rocks: 500 cm by the centres, 420 cm edge to edge, 463 cm of reach.
- **The probe** (removed 2026-12-30, the ready-made maps' live comparison does this now; it read `paintedaccess_spots.txt` in the mod's folder, lines "x y label"): once per game, each spot within
  80 m gets the game's own collision logged, every surface down from 20 m above the feet, with what it
  belongs to and whether it's climbable. The copy's view of the same spots (`sim.exe 31`) and
  `spots_compare.py` check one against the other. A trace starting inside something hits it again every
  20 cm; those runs aren't floors. At the mine's columns the copy had a hive-clump rock formation
  (`SMBP_Goblu_HiveClump`, from `Meshes/Goblu/OldRocks`) the game hasn't: it's in the data layer
  `DL_Goblu_06DestroyedBoat`, which was off. The copy also skipped the Démineur's mine balls
  (`SM_demineur_ball_ENVIRO`) as decoration: the game's collision has them, 19 hit by the probe, one a
  stepping stone between the first two columns. And the meshes the copy takes from OBJ exports (14, the
  balls among them) came mirrored in y, so all faced inwards: lines, which pass back faces, went through a
  ball's top and hit the inside of its bottom 2 m lower. `inst.py` flips y back. Now 332 of 371 spots match
  on the highest walkable surface; the rest are traces started inside a ball (the game hits every 20 cm
  down) and invisible walls (`top_compare.py`).
- **Data layers**: the offline copy loaded every streaming cell; 69 of Flying Waters' 141 belong to data
  layers (named for areas: 00Entry to 13RedTreeEnding, plus conditional ones). The log now has
  "data layers active" and "loaded" (`AWorldDataLayers::RepEffectiveActiveDataLayerNames`, instance names
  as the cells name them) at each level and each change; `layers_off.txt` keeps a layer's cells out of the
  copy (`cells_dl.json` maps cells to layers). At the Démineur the log listed only conditional layers
  (two active, two loaded), none of the area layers; every surface the probe hit is in cells outside any
  layer. Turning all the unlisted layers off changed nothing at the 371 spots or on the route, so the copy
  keeps only the one shown to be off (DestroyedBoat). Which area layers the game turns on where isn't
  known yet.
- **The copy's Blueprint pieces** are placed as Unreal composes transforms (scales per axis, rotations, no
  shear), not by matrix products, which skewed rotated pieces under an unevenly scaled root.

### Rooms (2026-12-20)

The game has no room labels, but the manor's arrival points (`Level.SpawnPoint.Manor.*`) stand in its
rooms. Their tags name characters and give the story away, so `strings::manor_rooms` has only the kind
of room. Said on coming within 4.5 m in plain view; after that the room is said with the objects in it
and its door is called by it. Forgotten when the game closes. Three spots have no kind in their tag
and are left out. Other levels haven't been looked at.

### Arriving (2026-12-20)

A target also counts as reached when the game offers to interact with it (`ActiveInteraction`,
`CanPlayerProcessInteraction`), and doesn't while more than 5 m of the route is still to walk, as
behind a wall.

### Pétanks (2026-12-22)

Played 2026-12-23: the Ancient Sanctuary's Blue one, chased onto its base and beaten. Guide gave the first two
steps ("Going round it", "Now straight at it"); the rest was done by ear with explore sounds. Not tried yet: a
whole chase with guide, any with autowalk, the other levels' ones.

From the scripts (`BP_EnemyWorld_Petank_Parent`, `BT_Flee`, `BT_FleeAiComponent`, `BP_FleePoint`) and the
placed actors in all twelve levels (`tools/assetdump/petank_survey.py`):

- It notices you within 5 m (55 m for the world map's chromatic one), then runs to one of the
  `LinkedFleePoints` of its `CurrentFleePoint`: the one most directly away from you
  (`FindNextFleePoint`, the smallest dot product). `CurrentFleePoint` changes when it arrives.
- Each has one point with `IsEndLocation`, 24-73 cm from its base (`BP_PetankBase_C`; 192 cm on the
  world map). There it stays, and only there does touching it start the fight. Strikes never do
  (`CanBeAttacked` is false).
- Fleeing the battle, or it fleeing, puts it back at its first point. The base's `PetankType` and light go to 0 once it's beaten.

The scanner names the Pétank and its base with their colour, a beaten one's base as "dark", and notes
"running" and "on its base".

Guide and autowalk (`src/ui/petank.cpp`, `src/core/herd.*`, `chase_frame`) take the shortest way over the
points to the end, and lead to where the game's rule picks the next one: "Going round it" (to a spot about
7.5 m from it, on the far side from where it should go, keeping 6 m away by `set_keep_away`), "Now
straight at it", "It's running", then where it stopped. On its base: "Walk into it"; the route ends 2 m
short, as for anything. The points themselves aren't shown by the game, so they're never spoken, only
walked by, like the rest of the map. `tests/test_herd.cpp` checks every point of every level leads to
the end this way.

In battle, the Green Pétank's glowing spot is one of its aim points in the review list, like any body part.

**Without guide.** The game plays the Pétank's voice and steps from where it is, at full volume within 5 m
and gone by about 30 m (attenuations `ATT_ENM_VO_ExtraSmall`, `ATT_ENM_Foley_Small`), and a louder call when it
notices you. The base only glows. So explore mode (`petanks_frame` in `src/ui/explore.cpp`) sounds both
while in sight within 50 m (the chromatic one: twice its sight), outside the pings' turns: `petank.wav`
every 0.6 s, every 0.3 s while it runs; `petank_base.wav` every 0.6 s while lit, between the Pétank's. "Pétank on its base" is
spoken once when it's there. Where to stand is the player's puzzle: roughly opposite the way it should go.
Out of sight, the base is still in the scanner with its direction.

To check in game: `[nav] Pétank` lines; that the two sounds are easy to tell apart and to place; that it runs where the log said it would; that going round doesn't
set it off early.

### Paint cages (2026-12-19)

Read from the scripts (assets/paintcage, k/*.txt decompiled); untested in game. `BP_PaintCage` (plain
Actor) is a solid 2 m sphere round a chest until `ActivationCount` reaches
`NumberOfRequiredActivations` (3). Its locks, `BP_FreeAimTarget_Button`, name the cage in
`ActorToTrigger`; a free-aim shot or an exploration attack destroys one and calls the cage's
`ButtonTrigger`. Each strips one of the three visible layers, so the count is fair to say. The last
turns the collision off; the actor goes 10 s later.

The calls between them don't pass the hook. The layer's fade timelines do
(`Disappear__UpdateFunc`, `DissapearBubble__UpdateFunc`): `nav::on_cage_layer` reads the count there,
and an open cage has the ground mapped afresh (`route::ground_changed`). Layers stripped within 5 s of
the cage loading come from the save and aren't said.

"In sight" (`cues::shot_clear`) is the game's aim ray from the character's head; the aim camera sits
beside it, so at an edge the two can differ.

The scanner learned `BP_MantaRay_Spline` because it names `BPI_Interaction`, but it doesn't answer
`OnInteractionRequested`; `learn_usable` now asks for that.

### Crates that shut the way (2026-12-25, played the same day)

A chest over Gestral Village (-3630 13826 1682) is on a path the game closes with stacks of crates and barrels, at
z 960, 1260 and 1660. The map knew them as solid, so guide ended at the rock under the chest with "can't find a way".

- When a search has been everywhere it could (not when it was cut short) and met some `BP_EnviroDestructible_Props_C`
  that still stand, it looks once more with them all ignored (`look_past_crates`). That map is `NavGrid::over`:
  the real one with only the crates' columns, and the steps and jumps near them, looked at afresh. The real map isn't changed.
- `core::blocked_by` finds the first crate in that route and ends it 1.5 m before it. Guide says "In the way: crate"
  and where; once something the map met is gone (`g_remapped`) it plans again.
- Not in the scanner's list: a second survey for it would double the work, and the village's own survey took 39 s.
- Offline copy: `assets/levels/gestralvillage` (`pick.py`, `cook.py`, `inst.py`, `sim2.exe crates x y z`). With the crates
  no way (18,000 places); without, found in about 2 s; the first in the way is at -3083 12090 964. The copy lacks some
  small props, and has not been compared with the game there.
- First play (`logs/paintedaccess-chest-2026-12-25.log`): the chest was reached, in five minutes. Three faults, fixed the
  same day, the fixes not tried in the game yet:
  - At the crate, guide pointed at the target itself: "In the way: barrel, 3 metres, northwest", then "south", 20 m back
    down. It points at what stands in the way now, and says nothing at a stop while a further route is looked for.
  - Each crate smashed, and each step off the route, began with the ordinary search, which went everywhere for 5 to 18 s
    before the crates were tried. Once crates have shut a target off, the look past them comes first (`g_shut_off`); in that
    log it took 0.03 to 0.7 s, twice about 3 s.
  - Autowalk pushed at a tight corner whose middle was 18 cm further than the wall let it go (12 cm counts as there), and
    each stall began the running search again, so it never ended. Held still 0.7 s, 45 cm counts (`core::Pinned`), and a
    stall leaves a running search alone.

### Numbers for shared names (2026-12-25, not tried in the game yet)

With the subtitles' names many people in Gestral Village are just "Gestral". Those who share a name get a number, "Gestral 3",
which stays theirs in every session (`core::NameNumbers`, by `lasting_id`; `data\numbers.txt`). They're given when
the scanner first lists a level, nearest first, and later ones get the next free number. Where the game has numbered names of its
own ("Gestral Kid 1"), the mod's is said as "Gestral Kid, number 2". A name only counts as shared once two with it are there at the
same time: camp keeps each character as several actors, one for each scene.

### Names from the conversation (2026-12-25, works in the game)

The scanner went by each person's `DialogueCharacter`, but the subtitles show the speaker each line of the conversation
gives (`StartRichDialogueLines`). In Gestral Village the gambler at the casino is "Gestral" by the first and "Gestral Gambler" by
the second, and those with none set were called by their class ("Gestral Skinny Main"). `conversation_speakers` reads who
speaks from the script of `DialogueToPlay` (`engine::script_objects`: the engine's own list of the objects a function
mentions, at an offset taken from the engine's source and seen to work in Gestral Village). One speaker besides the party: that name,
unless their own says more (`core::talker_name`). The log has `speakers of ...` for each conversation; "none found" for all
means the offset is wrong, and the old names are used.

**Not for spots with nobody there (2026-12-30, built, not tried in the game).** Bins, doors, paintings and crowds that start a
conversation are children of `BP_NPC_Dialogue_Empty_C`, a talking character with no body. They went by whoever speaks once
they're used, which was wrong (Lumière's furniture was "Gustave") or gave away what's found there (the bin, the hotel). Now each
has a plain name of its own in `strings::talk_spots`, which also says whether it's a thing (Objects, and the thing sound) or
people. It goes by the conversation (`DialogueToPlay`), as one class can serve two things: `BP_jRPG_NPC_Gate` is a gate in one
level and a cake in another. Spots of the same name get numbers, as people do. They're only listed while `talks()` says so. The
names come from the level data (what stands beside each, what's said), not from seeing them; Osquio's is a guess. The masks are
not told apart: which is which is the puzzle. One not in the list goes by its class's name (`unnamed_spot`). Two have no reach
(Tisseur, Esquie's poem): the game starts them itself, so they're never listed. All 199 talking classes were
read from the game files: no class with a body has this parent. The plain `BP_NPC_Dialogue_Empty_C` itself is not taken for one
unless its conversation is in the list: the Gestral Gambler is one, put where he stands, and still goes by the conversation. Gustave's data is `DA_Noah_DialogCharacter`; it now counts as the party's.

Lumière's bin with something in it is the same model as the seven others (`SM_Bin_01`), but has a pale blue `SpotLight` in it,
pointing up, 1 m of reach; no other bin has a light of its own. So it can be told apart by sight, and the user chose to keep
"Trashcan" for it and "Trashcan Useless" for the others.

### People with nothing to say (2026-12-25, not tried in the game yet)

The game's prompt goes by `IsInteractionAvailable` (`BP_jRPG_NPC_Dialog`: a dialogue set, allowed, not in one now). 21 of
the 104 gestrals placed in Gestral Village have no `DialogueToPlay`. The six visits that ended in silence in the
log of that day were all to such gestrals, and all their positions were right. `talks()` in nav.cpp asks the
game: no ping, and not in the scanner (first they were last in it, with "nothing to say"; the user had them taken out the same
day). It's asked on every scan, so someone who gets a conversation later is listed then. The log names each one left out.

### Painted boulders (2026-12-19)

`BP_BoulderBreak_Lvl1` (parent `BP_DamageableLevelElement_Parent`, a plain Actor; about 6.5 m wide)
plugs passages. Only a free-aim shot of its `RequiredDamageLevel` (1) breaks it: Paint Break,
unlocked by `DA_GA_SQT_PaintBreakUnlock` at camp. Breaking sets `IsDestroyed`, and the actor goes
once it has crumbled; a save that has it broken removes it on load. The scanner lists them under
Objects as "painted boulder" ("candy jar" for the Verso's drawing variant), and guide arrives at
the rock's edge (`nav::target_shape`, from its collision bounds). Untested in game.

Chest Regular12's pocket (-36865 8920 4237) is behind one at (-37596 9131 4136). The grapple pair
there goes from the pocket to a platform with a second chest, and back; it isn't a way in.

## Climbing (from the game's data, 2026-12-09)

The game's mantle (`MantleComponent`, ALS) only grabs ledges on its
`WalkableSurfaceDetectionChannel`, which the character sets to `ECC_GameTraceChannel6`, named
**Climbable** in `Config/DefaultEngine.ini` (extracted with `assetdump raw`), default response
Ignore. So only props placed to block it can be mantled: the `Climbable_Prop` collision profile,
or their own responses. Walls in general can't.

So the planner:

- climbs anything a jump lands on (up to the jump's apex less 10 cm, about 1 m here) without
  asking;
- above that, up to the game's `MaxLedgeHeight`, only onto a ledge whose top a downward trace on
  the Climbable channel hits. That trace is `LineTraceSingle` with `TraceTypeQuery8`: the trace
  channels are numbered Visibility, Camera, then the game's in order, and Climbable is the sixth
  of those. Derived from the engine's rule, not seen in play yet: the level probe logs
  `climbable channel: N of 441 downward lines hit within 10 m: <names>`. If it's 0 everywhere,
  the number is wrong.

The first chest that failed (Lumière, by the harbour, 6480 -33002) sits on lumber stacks. From
the level and model files (dumped with `assetdump`, read with small scripts):

| Stack | Height | Climbable |
|---|---|---|
| `SM_Lumber_Stack_01f`, stepped | steps at 0.8, 1.2-1.3, 2.4-2.7, 2.9, 3.3 m | no (model default) |
| `SM_Lumber_Stack_01a` | 2.7 m | yes (placed as `Climbable_Prop`) |
| `SM_Lumber_Stack_01e`, next to the chest | 3.25 m | yes |
| `SM_Lumber_Stack_01b`, under the chest | 3.3 m | no, but level with 01e |

The way up: jump onto 01f's low steps, mantle onto 01a (1.4 m up), mantle onto 01e (0.6 m), walk
across to the chest. The old 1 m cap ruled out the 1.4 m mantle, and mantles onto walls that
aren't climbable explain the six failed climbs.

**Still unreachable after that (third session).** The route never planned a climb: it ends on the
ground beside the stacks. The climbable stacks are 2.7 m and 3.25 m, above the 2.5 m a grounded
mantle reaches (`mantle 50-250` read in play), so the way up needs a first step. 01f's low steps
are 30-55 cm wide with taller planks beside them, so the capsule never fits centred on one and
the map doesn't count them as floors. How a sighted player gets onto the first step isn't known
(a wheelbarrow stands about 4 m away; ALS can also mantle from a jump, with its own range,
`FallingTraceSettings`). The probe now logs that range, and when a route can't get closer to a
target within 10 m, `area round <target>` lists every surface above the feet within 4 m: height,
"no room" (capsule doesn't fit centred: not a floor to the map), "slope", "climbable". The
Climbable channel's probe hit invisible walls and wall corners near the start and no floors,
which fits it being the right channel (invisible walls blocking it stops mantles through them).

**Settled by the area log (fourth session).** Heights above the feet: 01a's top 260 cm,
climbable, room to stand; 01e's 323 cm, climbable; 01f all slopes (nothing to stand on); between
01a and 01e one column of ground and one sloped edge. The game reads `mantle 50-250 (in the air
50-150)`. 260 is out of a grounded mantle's reach, but ALS checks for a ledge every tick in the
air while the stick is held (`FallingTraceSettings`, measured from the feet then), so a jump
(feet up 113 cm) reaches 263. The planner now climbs climbable ledges up to the higher of the two
(`climb_max`); auto-walk already jumps and holds the stick towards the ledge. From 01a's top it's
a 1.5 m run jump up 63 cm onto 01e. The 3 cm margin on the jump-climb is thin: if it fails in
play, that's where to look.

**It did (2026-12-30).** By the plaza's chest a ledge of 260 cm was tried again and again. In the logs the feet go up 93-99 cm in a
jump, not 113, and every climb over 250 failed (260, 264, 273); 01a's own was 249 from where it's taken. `climb_max` now counts 88%
of the apex: 250 cm. It's asked as a way is searched, so the ready-made maps hold as they are (`kMapRules` unchanged). Offline
(`assets/levels/leftover/ledge.cpp`) all 34 mapped levels, act 1 of Lumière too, reach the same places and things as before.

**Fifth session:** the jump-climb onto 01a worked all three times (`mantle: jump pressed (1),
249 cm up to go`, then on top). The run jump on to 01e didn't: at 350 cm/s, diagonally towards
the corner by the chest, it flew 3.1-3.9 m and came down 2.75 m lower, on the ground behind,
three times; the sloped rim there doesn't hold anyone. (It also said "arrived" in mid-air passing
the chest.) The planner only checked the nearest landing column; a jump carries as far as its
speed takes it. It now needs floor at the landing's height for the whole flight at full speed
(no 15% margin) plus 40 cm, which rules out the diagonal jump here and leaves the straight one
across 01e's flat top. Arrival now needs the player on the ground. Ledge guard fired on 01a's
edge (`ledge guard: drop 264 cm (ledge) ahead`) and the player confirmed it works.

## Jumps, measured and from the game's data (2026-12-09)

The player's test (four of each, flat ground, near Cyril, in a section held to a walk):

| Jump | Distance | Take-off speed |
|---|---|---|
| Standing, no stick | 0 | 0 |
| Standing, stick after take-off | 45-67 cm | 0 |
| Stick and jump together | 113-117 cm | 114-175 |
| Walking start | 117 cm | 175 |
| Sprint from standstill | 270-333 cm | 205-335 |
| Sprint with momentum | 387-488 cm | 582-720 |

Every jump rose 99 cm and lasted 0.63-0.70 s, tap or hold: the game always gives the full jump.
Distance is take-off speed times 0.667 s, plus air control. From the game's data:

- Speeds (`MovementModelTable_SF`, row Normal, VelocityDirection, Standing): walk 175, run 350,
  sprint 720. The mod had used 375 and 600: its read of `CurrentMovementSettings` never worked.
  The top speed with the stick over is now read live (`MaxWalkSpeed`): story sections can hold
  the player to a walk. In this session it was 175 from about 470 s on, by hand and in auto-walk,
  where the previous session ran at 350 in the same spot. The character's
  `LimitCharacterWorldMovement` / movement data queue does this; what calls it wasn't found in
  about 550 gameplay Blueprints.
- Ground acceleration: `ResponsiveMovement_Default` curve, 2500 cm/s^2 up to run speed, easing to
  500 at sprint: standstill to run about 0.14 s, to full sprint about 0.45 s.
- Air control: `AirControl` 1.0 (stock ALS 0.15), `MaxAcceleration` 600: 600 cm/s^2 in the air,
  topping out at the run speed. A standing jump with the stick held from take-off: 131 cm by the
  maths, 126-128 measured (ledge guard edge, running allowed).

So the planner has a standing jump: stop at the edge, then jump with the stick towards the
landing. It's preferred whenever it reaches (85% of its carry), because its distance doesn't
depend on the approach. Auto-walk walks to the edge, stops (speed under 30), presses Cross and
steers. The landing check uses its own carry (plus 20 cm). In the air auto-walk steers at a
point 60 cm past the landing, so full air control doesn't brake before the edge is cleared but
still brakes an overshoot. Guide says "walk to the edge and stop, then jump, Cross, stick
towards it".

The area log also showed every column under a solid reporting surfaces every 20 cm: the trace
below a surface starts inside the object, and a trace that starts inside a solid reports a hit
right there. The map now steps past those (`bStartPenetrating`) instead of testing each for a
floor, which was two wasted traces per 20 cm under every prop.

The "wall" on the route to the other chest, and the sprint jump on the way to this one, were a
flower stall: rows of 38 cm flower pots (`SM_FlowerPot_Cylinder_01`) with bouquets. No floor
fits there, so the map took them for a gap. A jump is now checked for something standing in the
gap (lines at 30 cm and knee height); if there is, it costs as much as a 15 m detour and is said
as "jump over it" rather than "jump the gap".

## Scanner names and heights (2026-12-17)

- **People** are named as the subtitles name them: a talking character's `DialogueCharacter`
  data asset, `CharacterName` (the field `BP_DialogueSystemComponent.GetCurrentSpeakerName`
  reads). Companions have none; theirs comes from the party's character data:
  `GetCharacterEnum` -> `BP_FL_CharacterDataHelpers.ToHardcodedName` -> the game instance's
  `GetCharacterByID` -> `GetCharacterDisplayName`, asked once per class.
- **Enemies** are named as battle names them: the encounter's row (`SelectedEncounter`, a row
  handle into the encounter table), its `Enemies` map of row handles into the enemy table, and
  each enemy's `EnemyDisplayName`; repeats counted ("2 Lancelier, Portier"). The mod reads the
  tables' `RowMap` and the map directly (engine.cpp: `data_table_row`, `struct_map_values`; the
  TMap layout is the Dumper-7 SDK's UnrealContainers.hpp). **Untested in game:** each name is
  logged once as `[nav] name: <class or row> -> "<name>"`, and a failure as "using the class
  name" / "gave no enemy names", falling back to the old internal names.
- Objects keep the mod's own words: the game shows no name for them, only a prompt.
- **Heights** are said in metres past 3 m, from the feet: "20 metres, north, 18 metres up".
  The distance and the list order stay flat (the part you walk).

## The world map on foot (2026-12-19)

From the scripts and level data; **untested in game**.

- **Entrances** are `BP_jRPG_MapTeleportPoint_Interactible_C`, nearly all in the persistent level,
  so they exist at any distance. Their `TeleportBox` is offset from the actor: 50 cm up times the
  actor's scale (8-15), so its middle is 4-7 m above its foot. Target point: the box's foot;
  arrival: the body inside the box (`target_shape`), which also goes for level exits elsewhere.
- **Names** follow the map screen (`WBP_LevelEntrancePOI.SetTitleTextVisibility`): the level is
  the objective or visited (`HasVisitedLevel`), and the tag isn't one of four second exits; plus
  the one whose box the player overlaps. Four second exits have no map tag, so the map leaves them
  out (Flying Waters, the Ancient Sanctuary and two later levels): the mod names them once the level
  is visited (the user's choice, 2026-12-24). Text: `GetLevelName`. Smoke: `GetLevelDifficulty`, 2 red
  and 3 blue. The game sets the colour as the map loads, so it can lag behind a level gained since.
- **Arriving**: the box's begin-overlap delegate is watched (`kEntrance`); logged as
  `[nav] entrance: ...`. No such line on walking in means the event doesn't reach the hook.
- **Objective**: `GetCurrentQuestLevelIdentifiers` gives map tags, matched to the entrances'
  `MiniMapIdentifierTag`; logged as `objective's levels on the map: ...`. A marked far end (arrival tag
  `.Exit` or `.EndPath`) the player hasn't been at gives way to the level's other entrance
  (`core::objective_ends`; `objective's entrances: ...`): Stone Wave Cliffs' marker is on its exit, over
  water. Far ends are named "... exit". With none marked, the
  nearest story trigger as elsewhere.
- **Bridges** (`BP_GPE_InteractibleBridge_C`): `IsBridgeEnabled` read once a second. One found
  newly on clears the remembered ground and restarts the route (`bridge ... is on`).
- **No jumping**: the pawn's `JumpMaxCount` is 0 (`MoveLimits::can_jump`), so no jump or mantle
  moves are planned. The climb hangs on the same check (`CanJump`).

### Riding Esquie (`core/riding.h`, `body_frame` in `nav_route.cpp`; 2026-12-25, not tried in game)

- Getting on swaps the pawn for `BP_WorldMapCharacter_C` (capsule radius 280, half height 300; run 350, sprint
  2000 cm/s). Each body has its own map, kept while the other is in use (since 2026-12-27; it was thrown away before), and an active guide plans a new route
  ("Riding, new route" / "On foot, new route"). Autowalk stops, and won't start while riding. No jumps, climbs or
  links are planned for him.
- On foot, the game's zones (`BP_WorldMapZoneBase_C`: rough ground, water, closed) are solid: they block `Pawn`.
  Esquie's channel, `WorldMapCharacter` (24), passes them; no profile has it, so his traces use the Pawn profile
  and look through whatever doesn't block channel 24 (`Tracer::as_channel`).
- His script stops him by zone instead (`TryEnterZone`, `DT_WorldMapZoneTypeRestrictions`): walkable and rough are
  open; water once unlocked; closed never; no zone at all counts as water. The map asks the same with an overlap
  per floor. Zones he's already in when he gets on don't count, as in the game's own ray. If the rule doesn't fit
  the ground he stands on, it's left out and logged (`riding on ground the zones wouldn't allow`).
- What's in the way (`Beyond` in `nav_route.cpp`, 2026-12-28, not tried in game): where the survey finds no way, the
  scanner, guide's refusal and the end of a partial route say "past rough ground", "across water" or (riding, with
  water unlocked) "across deep water" in place of "no way found". Two more surveys on foot take the zones for rough
  ground, then for water as well, as open (`Tracer::see_through`, `core::left_out`); one does riding, as if he had
  both skills. They have 150 cm squares, run on the survey's turns, begin again 50 m from where they began, and only
  count where they got to the player's feet. The answer comes from the zones along the way they found
  (`Planner::way_to`, `core::crossed`): a way that crosses none is one the map missed, and stays "no way found". So
  does one too narrow for the squares, anything over 130 m or so off, and everything until they're done. Until then
  the end of a route falls back on a look 2 to 4 m ahead (`barrier`). Log: `[nav] beyond ...`, `the way to ... left out`.
- Played 2026-12-28: riding over rough ground works (Twilight Quarry to Flying Waters). On foot it failed: guide's own
  search kept those surveys from running ("still looking" for a minute), one took 40 s, and by the ridge's edge one was
  over after a single place, its square's middle shut in. So guide and autowalk now ask for their one target
  (`Crossing`, `crossing_frame`; about 1000 squares offline), by turns with a search over 1 s and before a refusal.
  Starts are loose (`PlanRequest::loose_start`): any square round the feet with a clear line to it. After 4 s without a
  route: "There's a way, past rough ground. Still looking for another." Log: `[nav] with rough ground left out: ...`.
  Not played yet.
- Swimming: the sea's surface (z -16, `BP_FluxSurface_Coastline`) isn't solid. Esquie wades on the landscape under
  it, mostly at -350 (heights read from the packed level at the 914 water zones, 2026-12-25), so routes over water
  are ordinary ones. Boat mode begins by itself on coming into a water zone.
- Flying (`g_aloft`, `fly_frame`): his `CurrentMovementMode` is 2. X takes off and lands, R1 goes up, L1 down; the
  left stick only moves level. No map, survey, ledge guard, balance tone or explore sounds. Guide points straight at
  the target: the direction, the distance at marks (`core::FlightTalk`), how far above or below, and "Over X".
  Coming down counts as flying until he's on the ground; then "Landed, new route".
- In the air every 300 ms his body is swept towards the target at his height, 300 m or 6 s ahead (`air_ahead`). Met
  something: the lowest of a set of heights up to 640 m that's clear ("Go up, about 60 metres", then "High
  enough"), else the side that opens first ("Blocked ahead, go round to the left"). Said again every 6 s while it
  holds (`core::AirTalk`); the beacon is high while there's something to climb over. Meshes the game hasn't loaded
  that far off can't be met yet; the landscape is always there. Log: `[nav] in the air: ...`.
- "Where am I" while flying gives the height over the ground, or over the water where the ground is below the sea.
- Log: `[nav] riding: ...`, `got on Esquie`, `got off Esquie`.

### Camping and the Esquie prompt (`prompts_tick` in `src/ui/world_map.cpp`)

The Esquie prompt works like the camp one below, from `CanMount` ("Can summon Esquie", "Can dismount"); right after
getting on or off, that the other is possible isn't said. The take-off/landing prompt is the same: `CanLand` holds
"can take off" on the ground and "can land" in the air.


`BP_WorldMapUIManager.CanCamp` is what the HUD's camp prompt shows. The game sets it every tick
(`BP_WorldMapControllerComponent.CanCamp`: not in the air or on water, no enemy within 10 m, an
ordinary zone), through calls the hook doesn't see, so it's polled at 5 Hz. A change is said after it
has held for a second (`core/settled_flag.h`), only while the prompt is on screen and the player is
in control. On arriving, only "Can camp" is said. Logged: `[screen] camp prompt: ...`.

### The map screen (`src/ui/world_map.cpp`)

`WBP_MiniMap_Main`, opened over the paused game. Everything it shows, and where it goes:

| Shown | Read |
|---|---|
| an icon per entrance (`LevelPOIWidgets`, map tag and level -> `WBP_LevelEntrancePOI`) | scanner items while the map is open, matched to the entrance actor by tag and level |
| its name (`TitleTextContainer`), the objective mark (`bIsQuestObjective`) | with the item; a hidden name is "Unknown entrance" |
| the icon's picture | not said: there's no text for it |
| the player's arrow | "Facing ..." on opening, from the character's own yaw |
| the reticle lighting an icon (`Is Hovered`) | said once it has rested there 200 ms |
| the side prompts and Back | the last item |
| the land, masked where undiscovered | not readable (a picture) |

North is up (`BP_MiniMapCapture.ConvertLocationToMapLocation`: up is +X, right is +Y). The game
leaves out entrances with no map tag, and those in undiscovered parts unless they're the objective.
Logged on opening: `[screen] world map: N places`, then each.

## Known gaps

- Everything above is unverified in play.
- Climbing walls that fork (Frozen Heart, Gestral Beach's challenges) aren't linked; routes stop short of them. The on-wall guidance covers climbing them.
- The map is in memory only and rebuilt each visit to a level.
- Ledge guard late: on narrow ground, found 2026-12-29. A walk within 25 degrees of a beam was looked at as if along it, so drifting off its side
  warned only 33-66 ms before the fall. Now `core::side_near` watches the side. Played the same day: it held, but two slow drifts got
  through, both ending 54 cm off the middle on the beam's rounded side (normal z 0.63). The ring gave the beam's direction 3 degrees off on average, up to 8,
  and from 40 cm off often didn't see it at all. Now `core::true_across` measures it from the strip's middle 50 cm on and back, and the beam is kept near its side. Played the same
  day: held twice near the side for 0.3 s while the player went on 10 and 13 degrees aside. The small push taken out of the stick was within the
  game's dead zone (0.2 on each axis), so nothing changed. The guard now works on the stick as the game makes it (`core::after_dead_zone`), turns in up to
  6 degrees within 15 cm of the side (`core::lean_in`), and steadies the beam's direction over several looks (not played).
- Ledge guard at a jump guide gives: it stands aside only from a sprint for a sprint jump (over run speed + 30). Two falls at 312 and 350 cm/s, no jump pressed (2026-12-29). Any other late warning is unexplained: look for
  "over an edge with the ledge guard on". Not the distance: a sprint of 720 cm/s stops in about 55 cm and it looks 190 cm ahead.
- Explore mode (below) is untested in play.
- Placeholder tones until real sounds are sourced.

## Waypoint reached (2026-12-30, not played)

`waypoint.wav`, guide only, as `advance` passes a point `core::milestone` picks: a move done, or a turn of more than 45 degrees over
3 m either side. A route's points are mostly neither: in 1,077 logged routes 10,193 points, about 1,060 sounds, one in 44 m. Not at a
take-off (guide names the move there) nor the end (`arrived.wav`). At most one in 0.8 s, and none within 3 m of the last for 10 s.
Logged: `[nav] waypoint reached: <move> x y z`.

## Explore mode (2026-12-15)

For walking about without guide: the player takes in the surroundings by ear, as a sighted player
takes in a room at a glance (the goal set on 2026-12-09). The scanner stays. Written offline;
**not yet tested in the game.** Code: `src/ui/explore.cpp` (sounds), `src/core/explore.*` (the
maths, tested), marks in `src/ui/nav.cpp` and `src/core/marks.*`, the text prompt in `ui.cpp`
and `src/core/text_entry.*`.

Explore sounds are switched on and off with their command (hold Select, right stick down; or L).
With guide and autowalk they go on (2026-12-30: loot passed on the way is heard). Guide's own cues for its moves are the same
`jump.wav` and `action.wav`; its words tell them apart (the user's call). They're quiet in battle, in the mark name prompt, while the game holds
the controls (the beacon's rule: paused, a conversation, window not in front) and in the air or a
traversal move. The log says `[explore] quiet: <why>` or `sounding` when that changes.

**Wall hum.** Four looping hums, one per direction relative to the camera (as the stick moves):
ahead, right, behind, left, each its own pitch (ahead a fifth up, right a major third up, left the
base, behind a fourth down; `core::wall_voice`). Right and left are panned fully, ahead and behind
centred, so a corner is two hums at once. Each direction is one straight line at knee height (a
step and 10 cm) and one at chest height, out to 2 m from the body's edge (`kWallRange`); the nearer
hit counts. Stairs and ramps (a walkable normal) and people don't. The hum is full touching the wall
and fades to 15 % at 2 m, then stops; because it's one straight line, walking along a wall and past
its end stops that side's hum at once (an opening). Uses the player's collision traces, so the
game's invisible walls hum too: that's the edge a sighted player sees as the end of the walkable
area. `[explore] wall <direction> N cm` / `gone` on each change. On the world map, rough ground and water have loops of
their own in its place (`wall_near`, `wall_rough`, `wall_water`), with the same pitches and sides. Riding, his script
and not collision stops him at water, so its zones are looked for every 50 cm out to 2 m.

**Pings.** Every 2 s the things within 20 m across and 10 m up or down are gathered: the scanner's
people (`BP_jRPG_NPC_Base_C`, camp Maelle; not the companions walking with you), objects
(`BP_jRPG_InteractionObject_Base_C`, `BP_InteractionObjectBase_C`; not looted chests, not the
traversal Blueprints), exits (`BP_jRPG_MapTeleportPoint_C`), expedition flags (`BP_jRPG_SavePointDialog_C`, a plain Actor:
missed by the first version, Spring Meadows 2026-12-15), anything else with the game's interaction
interface `BPI_Interaction_C` (a thing to use; its class is logged once as `new usable thing`), and the route map's traversal points
(each end of ladders and ropes, grapple ranges, jump spots, climbing walls' entry holds, forks
included). Enemies (`BP_jRPG_Enemy_World_Base_Seamless_C`; not Pétanks, see there) play the strike ping's `strike.wav`,
and leave the one in reach to the strike range ping (every 0.3 s, twice as fast) when that assist is on
(2026-12-22; played 2026-12-23). Not hidden actors (`bHidden`) or story triggers. Smashable props carry the interaction interface too (`BP_EnviroDestructible_*` crates and barrels,
`BP_Parent_BreakableLamp`): the game clusters them round chests, and in the first test five crates
pinging the same sound in turn from 85 to 120 degrees drowned out the chest 3 m away ("the cues
bounce everywhere", Spring Meadows 2026-12-15). They now have their own quieter knock
(`breakable.wav`, 0.6 of the volume) and their own switch, and come after everything else for the 6
places.

Grapples ping from the grapple itself (its `Grapple` mesh), not from where guide sends you. Checked
in Lumiere's level data (2026-12-16): the throw area is the `InteractionRange` sphere, invisible,
15-19 m from the grapple and about 4 m below it, and it failed the sight check even 3.6 m away.
What a sighted player sees (BP_GrapplePoint's script): the grapple model only; in the throw area the
arm ring glows light blue, `SFX_CHAR_Common_GrapplingHook_Available` plays from the hand and the pad
rumbles; Square throws only if the grapple was drawn on screen in the last 0.2 s
(`WasRecentlyRendered(0.2)`). Jump spots show a ring effect (`FX_EnergyRing`); ropes an effect and
their own idle loop sound (`SFX_CHAR_Common_Rope_Idle`). Something out of sight is logged once as
`out of sight: <name> N m, blocked by <actor> at A of B cm, C cm below/above the aim, normal z`.
Exits are looked for at their foot, at eye level and at the middle of their box (`core::exit_sight_heights`), and seen if one
of the three is. Only the foot was tried until 2026-12-30, and a rise in the ground hid it: the saved logs have some 30 exits
out of sight that way, against 7 heard. The log line is about the foot. The exits are heard in play since (2026-12-31).

Grapples ping from anywhere in their throw area: within 30 m across, or the grapple's distance from
the throw area's far edge plus 2 m if that's further (and the same for height, at least 10 m). A
fixed 30 m missed one in Spring Meadows whose grapple is 30 m from its throw area's centre and 9 m
up (34 m from where the player stood, 2026-12-16); a grapple skipped for range within 50 m is logged
once (`grapple out of range: ...`). Everything else pings within 20 m. In Spring Meadows (2026-12-16) the grapple up the cliff was 20.9 m across
and 7.7 m up from the player standing in its throw area, so it was never a candidate, and the one
ping heard was the other grapple (the one used from the top), whose model sits about 2.4 m under
the player's feet at the bottom. The sight line looks through invisible walls
(`SF_GeneratedInvisibleWallBase`, `SF_InvisibleWall`): they block the Visibility channel (the grapple
21 m off was hidden by one 4 m away) but not the eye; it retraces past up to 16, including the
corner posts the generated walls are strung between (`BP_WallCorner`, in LevelTools/InvisibleWalls).
Four weren't enough along a cliff edge, and corner posts weren't on the list (2026-12-17). A grapple
counts as seen when the line gets within 3 m of it (75 cm for everything else): lines stopped 1.9-3 m
short of grapples, on the rock or cliff edge they're set on.
A grapple pings only while the player is nearer its throw area than its landing spot (its
take-off side), so the one used from the top of a cliff stays quiet at the bottom.

Nearest first, each is checked
for line of sight on the Visibility channel from eye height (`engine::Tracer::visible`) until 6 are
in sight (12 when they ping together).

How they ping is `explore_pings` (2026-12-22, the user's design; played 2026-12-23):
- `together` (default): everything on one beat, every 0.6 s, so each thing can be followed as it moves
  (`core::PingChorus`). Things with the same sound come 80 ms after each other, and those within 8 m of
  each other also differ a little in pitch (at most 0.08, less than height does). Each keeps its place
  and pitch while it's in the list, whichever is nearer.
- `in_turn`: the nearest 6, one ping every 0.3 s to the one pinged longest ago (`core::PingSchedule`), each
  at most every 0.6 s; with 6 in sight, about every 2 s.

Sounds: `loot.wav` for chests (the level dumps place no other pickup class:
the glowing items are `BP_Chest_Regular` too), `thing.wav` for other objects, `person.wav`,
`exit.wav`, and guide's own `jump.wav` for jump spots and `action.wav` for the other traversal
points. Panned by bearing; full volume within 3 m, down to 30 % at 20 m; pitch 1 ahead and to the
sides, easing down to 0.7 straight behind (the user's call, like the wall hum), and up to 0.1 higher
or lower for height (6 m), so height never sounds like behind. `[explore] ping <name> (<kind>) N m,
bearing B, rise R` the first time each is pinged; `N things within 20 m, C checked, S in sight`
when that changes.

**Marks.** Drop mark (K) takes where the feet are and the camera's yaw, then asks for a name
(a text prompt: typed characters are spoken, Backspace says what it removed, Enter saves, Escape
cancels; on a controller X saves, Circle cancels, Square deletes a character). An empty name saves
as "Mark N". While the prompt is up the game sees neither keyboard nor controller, as with the
settings menu. Marks are the scanner's last category, Marks (this level's, nearest first; not in
Everything), so next/previous item, where is it, guide and autowalk work on them. Autowalk arriving
at a mark turns the camera to the yaw it was dropped with (`faced the mark: yaw N`). Rename mark (H)
and delete mark (J, press twice within 2 s) act on the selected mark. Saved to
`data\marks.txt` in the mod's folder, one tab-separated line per mark (level, x, y, z, yaw,
name), rewritten on each change; `[marks] added / renamed / deleted` in the log.

**Hidden (2026-12-25, the user's idea; not tried in the game yet).** About 80 gestrals in their village can be talked to,
many only for atmosphere. Which ones aren't worth another visit is the player's to find out: hide item (hold X with
Select, or Delete) takes the selected person, object or exit out of the scanner's other categories and
the explore sounds. The same command unhides it, at once or from the last category, Hidden: this level's, nearest first,
at any distance. The next item after hiding is the one that followed.

- It's that one actor (`core::lasting_id`), never its name: all 205 names looked at in the village's data are different.
  Placed actors carry an id from the editor (`UAID`); a plain name gets its part of the level in front. What the game
  makes as it runs (companions) is numbered anew each time and "can't be hidden"; nor can enemies, story triggers,
  places and marks.
- Far off, its actor may not be loaded: where it was when hidden is used then (`Item::place`, "hidden:" and the id).
- `data\hidden.txt` in the mod's folder; `[hidden] hid / unhid` in the log.

Settings (`[navigation]`): `explore` (on at start; off by default until tested), and one switch per
kind: `explore_walls`, `explore_things` (loot and objects), `explore_people`, `explore_exits`,
`explore_enemies`, `explore_traversal`, `explore_breakables`, `explore_ways`. The sound glossary has all nine new sounds, and
since 2026-12-30 each sound's volume (`[sound_volumes]`, `core/sounds.h`; no cap, so a few can distort near 200: the user's call).

Fixed in code, to tune after play: the 2 m wall range, the 20 m ping range, 12 things at once
(6 in turn), the 0.6 s beat, the 80 ms gap and the pitch steps, the list gathered every 2 s.

### Places (2026-12-23)

The scanner's Flags category (called Places, with the known exits and marks in it too, until 2026-12-30: both have a category of
their own) lists the used flags. Known exits are kept here as well, for Exits.

`src/ui/places.cpp`, `core::NearestPlace`. The game names a level's areas only through its expedition
flags: a flag's `SpawnPointTag` has a name in `SubAreas` of the level's row in the level table
(`FL_jRPG_CustomFunctionLibrary.GetLevelDataDT`, the row whose `LevelAssetName` is the world's name).
A flag is used once its tag is in the game instance's `UnlockedSpawnPoints` for the level. Its
`Activated` is something else: whether the pole is shown. Only a used flag is named, since the player
learns the name from its menu. Since 2026-12-30 (not played) positions are
kept in `data\places.txt`, over reloads and sessions: the game loads levels in parts, and used flags were missing for
minutes (Stone Wave Cliffs, 2026-12-29: 3 of 6 at first). A used flag the mod hasn't been near since then still isn't known. A
kept flag is listed only if the save being played has used it; exits are kept for all saves alike. An exit is known once in sight
within 50 m, listed under Exits by the scanner, or used: within 20 m in the first 5 s in a level, or its box within 3 m
(`core::exit_used`; `[places] exit beside the arrival` / `being used` in the log). It's then in Exits at any distance. Until
2026-12-30 only sight and being read out counted, so the entrance the player came in by could be missing.
Exits are named by `core::exit_names`: `DestinationSpawnPointTag` ends in Entry/Entrance or Exit: "Entrance" and "Exit" where a level has both ends (read from all
65 level files), the rest are numbered by actor name. `[places] known from before: ...` in the log.

"Near X" is said when another used flag becomes the nearest by 15 m, within 100 m, not for the first
one after loading and not at the flag itself. The game doesn't mark where an area ends, so it's never
"in X".

### Ways on (2026-12-23, not tried in the game yet)

`src/core/ways.*` (tested), run by `nav_route.cpp` (`ways_frame`), used by explore and `places.cpp`.
A second survey takes in the walked ground within 35 m (`PlanRequest::ground_only`), sorted into 1 m
slices by walking distance. Slices split into pieces where the ground does, and each piece is followed
outwards: one that goes deep enough is a way, and pieces that meet again behind a pillar are one. A way
counts only if its mouth is within 25 m and in sight. Strips under 1.2 m wide that end or come back to
other ground are gaps behind rocks, not ways; narrow ones that lead on count.

The survey shares the big one's turns, 2 ms in 10 at first. The sorting took 10-50 ms offline, so it's on its own thread,
which uses only the finished survey. It lists the mouths it needs checked for sight and is run again with
the answers. Worked out again every 3 m while explore is on or "where am I" was asked. Each is logged:
`[nav] ways on from ...: N in T ms`.

Explore plays `way.wav` towards each once, left to right, the way back last, at three ways or more with
the third within 20 m (`core::ForkWatch`; again after 25 m away). "Where am I" says them, with ropes,
ladders, grapples, climbing walls, jump spots and doors that aren't open, if in sight. "Walked" is ground
walked this visit. Where a way leads, or that it ends, is never said.

Offline, against a player's written walkthrough of the Sanctuary Maze: the forks it describes on the
ground were found, except the shallow chest alcove in the Attack Lifesteal cave. The flower field's edge
gives 5-6 ways, too many. The Manor gave no false forks; Flying Waters had a few narrow ways that are
probably false.

### Not explored yet (2026-12-30, played in the Sanctuary the same day)

`src/core/explored.*` (tested), `src/ui/unexplored.cpp` (the record), `next_unexplored` in `nav.cpp` (the command), `ground_frame`
in `nav_route.cpp` (reads the surveys). The command selects the nearest place in the level the player hasn't been to, like the
objective command; where is it, guide, autowalk and hide then work on it. The user's design: works with no ready-made map.

- **Kept:** a point for each 5 m square walked on foot, and the open spots; nothing else. About 5 KB for the Sanctuary walk. A file
  per level in `paintedaccess\explored\slot N`, written every 15 s and on leaving. `N` is the save manager's `SelectedSlot` + 1. A new
  game sets the game instance's `TimePlayed` to 0 and a new game plus raises `FinishedGameCount` (from the scripts): then the
  record starts again (`playthrough.txt`, `core::Playthrough`), and the old one is kept as `slot N before`.
- **Spots:** after each survey, the big one and the short one for the ways on (which now runs wherever the player walks), all ground
  within 35 m on foot of walked ground is sorted into squares of 15 m, each joined piece of ground in one apart. One never walked
  in is unexplored; those side by side are one spot. A jump, drop, climb or rope counts as 3 m, so the ground past it is seen.
- **Left out:** pieces under 18 m2, ways seen to end within 12 m, ground within 12 m of an exit or 30 m of a hidden spot.
- A look that doesn't reach a spot leaves it, so far ones last between sessions. One the player picked doesn't move.
- **Painted boulders** seen within 20 m are spots too, until they're gone. Shut doors are looked past ("behind a closed door").
- **Looked at again** (`Explored::to_check`, `spot_frame`), without a ready-made map only: the short look that finds a spot sees the start
  of it, and the big survey that would see it to its end took 142 s in Lumière, finished once in ten minutes, and took 11 of 21 spots
  off. So each spot within 80 m gets a short look from where it is, one at a time, every other turn at most, never with a route on,
  and again only once some 20 m more are walked near it. Lumière's walk replayed without its map, short looks only: 18 spots before,
  12 after, 11 with the map; 126 such looks, 60 ms each. Sanctuary 15 and 14, Esquie's Nest 3 and 3, Yellow Harvest 25 and 25. Not
  played. Log: `[explored] a look from the spot at`.
- **Hidden spots** are in the scanner's Hidden category, and the hide command there brings one back (the user hid one by a flag
  and couldn't find it again, 2026-12-30).
- **Done early:** a spot is explored once the player is in its ground, up to some metres short of it. Guide and autowalk to it then
  end ("Spot explored", or "Arrived" within 3 m), and where is it, guide and autowalk say so of a selected one.
- **Presses in a row** go on to the next nearest within 8 s, but after next or previous item or category, or the objective, the
  nearest comes first again.
- Not on the world map, not in the camp, not while riding. No count and no percentage: the user's call.
- Offline (`assets/levels/leftover/play.cpp`: logged walks on the exact copies with this code): Sanctuary 12 spots, Esquie's Nest 4,
  the same with and without its map; Yellow Harvest 24 without (part of the walk) and 28 with; Stone Wave Cliffs no spots out on
  the sea bed without its map, short looks only (big ones took too long on the copy). A big look sorts in 40-280 ms, on its own thread.
- Log: `[explored]`, and `[nav] unexplored: ...` with the nearest 12 at each press.

### Explore mode: test checklist

1. Toggle on (right stick down): "Explore sounds on.", `[explore] on`, `sounding`.
2. Walk along a wall: its side hums; past its end the hum stops (`wall right gone`). Stand in a
   corner: two pitches. Open ground: silence. Stairs and ramps don't hum.
3. A chest in view pings; walk behind a wall and it stops (`in sight` count drops). Something behind
   you sounds lower. Check whether invisible walls block sight (a chest seen across an edge).
4. People, an exit, a ladder or grapple: their own sounds.
5. Guide or autowalk: explore goes on.
6. Drop a mark, type a name, Enter: "Marked <name>". Marks category lists it; where is it, guide,
   autowalk to it (facing on arrival). Rename, delete (twice). Leave the level and come back, and
   restart the game: still there.
7. Possible trouble: the key that opened the prompt repeating into it if held long (it'd type a
   letter).

## Route start on the wrong floor (2026-12-10)

A fresh save, guide to the flower in Lumière's gardens: "No full route found" after 4.2 s (5117
expansions, 145,410 world queries), though the flower was 2 m away. The route started at z 6563
with the player standing at about 7170: the column under the feet had no floor at the feet, and
`find_start` took the highest floor below, another level 6 m down. Every replan after it was the
same (the player was 6 m "off the route"), every 0.35 s. What the map missed there isn't known.
Now, standing, the start floor must be within a step (+60 cm) below the feet; if neither that
column nor the two rings round it have one, the route starts at the feet. The log then says
"route start: no floor mapped at the feet" with the column's floors.

## Guide directions (2026-12-10)

Directions are camera-relative: the game moves the character relative to the camera
(`ForwardMovementAction` adds input along `GetAimingRotation`), and its camera only turns on
right stick or mouse, scripted cameras (`AC_jRPG_DynamicCameraManager`) and recentre requests
(`BP_CameraControllerComponent`; R3 is the game's camera reset). A log from a fresh save had 341
direction words, 213 within 1 s of the one before and 36 back-and-forth flips within 1.5 s.
Two causes seen in it: walking straight past a corner point a little to one side swings its
bearing, then snaps back when the route moves on; and a bearing near a slice edge wobbles across
it. Now guide points about 5 m along the route (stopping at a turn over 45 degrees and at a
move's take-off), and a new direction is spoken only 10 degrees past the edge of the last one's
slice. Each spoken direction logs "direction N: bearing, camera yaw, aim" to check this in play.

## Drops through invisible walls (2026-12-10)

Guide to the story point after the gardens cutscene said "drop down, about 6 metres" at about
(8025, -25625, 8186) onto a floor at 7602, and the player couldn't. Lumière's level data has a
line of `SF_GeneratedInvisibleWallBoxComponent` boxes along that edge (100 cm thick, 15 m tall,
centred at z 8629, from about (7989, -25998) to (8131, -24833)). The drop's end point stood 10 cm
from the wall's face there, and 4 cm at the drop routes tried later from (8125, -25175). The drop
check was two thin lines between the cell centres, which stop short of the wall. Now it also
sweeps the character's capsule (radius x0.9, lifted 15 cm) out to the end point, as jumps do.
The ledge guard measured a 1 m drop at the same edge; what that 1 m ledge is wasn't checked.

## Stone Wave Cliffs: chests a long way round, and a rolled-up rope (2026-12-28)

From the shore (-5400 4083 -1850) the chest by the airship (-12536 8181 -1794) is about 80 m off. The way there: the grapple
back at -444 5418, round the east side (x up to 10100), the lantern path west, the grapple at -9113 10645: 458 m. The rope
by the chest (-12949 8586) goes on up to the flag, and to the chests at -15696 4516 (581 m from -10535 -413) and -10449 5759.

- The quick look (`core/scout`) took the whole search's range, 105 m there, and said "none" within a second. The whole
  search then looked 200 m off, but too slowly, and was cut off. The sweep now reaches `kReach` (400 m) and 16,000 places.
- Big squares miss a crawl half a metre wide. `core::crawl_links` lays ways through the crouch boxes for that map only, along
  both axes; the stretch in small squares then has to go through the passage itself.
- The rope at -6305 4230 (`..._C87F5409F1ECC9C001_1326714861`) isn't activated and has only `CanBeActivatedFromTop`. The mod
  listed "bottom", the end nearer the player's height; Square did nothing there (the log says "active none").
  `nav::rope_state` gives the usable ends, for the links and for where the scanner and guide point. Its top is past the
  crawl at -7009 5446.

Offline (`assets/levels/seacliff`; heights are cm + 6000 in the copy): 502 of 519 floor heights from the log within 20 cm.
`sim.exe scout x y z tx ty tz range` runs the quick look and its stretches. All three ways were found whole, 6 to 20 s of
one core for new ground. Not played yet.

## Ropes and raised targets (2026-12-11)

Ropes: `BP_GPE_Rope_C.IsInteractionAvailable` allows use from either end once the rope's
`BP_GPE_InternalActivationComponent` is activated; while it's rolled up, only from an end whose
`CanBeActivatedFromTop/Bottom` is set. The mod had read those flags as "usable from". Lumière's
cliff rope (`..._C87F5409F1EC030E02_1075633524`, top at about 14244, -44826, 8869) has
`IsActivatedByDefault` false and both flags off (class defaults: activated, top on, bottom off), so
it was never a link and routes stopped 17 m above the zone below it. Now links follow
`IsActivated()`; a rope that isn't, and can't be activated by the player, is logged once. The link
list is logged whenever its content changes (it was only on a change of count).

Raised targets: a `BP_GameActionTriggerZone` is a `TriggerBox` (extent 200 by default, sized per
zone) or, for `_Sphere`, a `TriggerSphere` (radius 300); the game triggers on overlap. The mod
used the centre point: a zone centred 3.5 m above the floor never counted as arrived, and its
search found no goal within the 2.5 m height window and ran 13.8 s. Grapple points showed the same
(prompt shown, no "arrived"). Now `nav::target_shape` reads the box extent, sphere radius or a
grapple's `InteractionRange`; the route's goal is any floor where the body would touch it, and
arrival is the body inside it. The goal test also uses the plain distance across (the weighted
estimate had shrunk every goal radius by 1.3).

## Story triggers by area (2026-12-11)

Counted from the level files (`BP_GameActionTriggerZone*` actors in each main level's
`_Generated_` chunks): Lumière about 80 (music, sounds, autosave, hints, overheard talk, the Maelle
chase chain, cutscenes, quest updates, fights); Spring Meadows 1; Goblu 3. Lumière is the outlier,
so "story point" can't be a main way to find the way after it. In the scanner they're their own
category, Story triggers, and not in Everything: they're invisible.

## Drops past the edge, and routes out of date (2026-12-11)

The 2026-12-10 evening log had five "drop down" instructions, none taken. Four were 6 m drops in
upper Lumière (from about (8975,-18975), (9625,-23775), (9125,-26125) and (10275,-28075)). Checked
against all 4283 `SF_GeneratedInvisibleWallBoxComponent` boxes of Lumière (found with assetdump's
new `find` mode, which reads in memory and writes nothing): no wall crosses the drop, but at each
a line of wall stands 1-2 m beyond the drop's end at the upper floor's height. The game generates
those along walkable edges, so the upper floor most likely continues past where the mod's map
ends it. Not confirmed; the log now has a `drop ...` block per new drop place, with the edge,
landing, +50 and +100 cm columns: each surface a line hits, its slope, and whether the character
fits on it.

The fifth, "drop down, about 1 metre", was a 4.7 s search begun while the player stood on
something 90 cm high; they'd jumped off before it finished. A search that ends with the player
more than 3 m away or a step and 15 cm higher or lower than at its start now searches again from
where they are (at most twice in a row; logged as "route out of date").

## Compass, camera snap and the game's camera turns (2026-12-12)

**Each level's north.** The game shows a compass in levels (`OverlayCompass`, a
`WBP_WorldMapCompass` in `WBP_Exploration_HUD`, visible when not on the world map, part of the
HUD overlay that comes up with the quest objective). It turns its dial to
`LevelCompassYawOffset - camera yaw`, the offset coming from the level's row of `DT_LevelData`
(found by level file name, `FindCurrentLevelData`). So a level's north is the world yaw equal to
its offset: Lumière 90 (+Y), Spring Meadows 150, Old Lumière 180, the world map 0. The mod used
+X before. The table is built into the mod (`core/level_north.cpp`, generated from the game's
table, keyed by the UWorld's name), since `FindCurrentLevelData`'s output struct has members the
mod's `Call` can't take. A level missing from it is logged and uses +X. Regenerate after a game
update that changes the table. Assumed, not seen: the dial picture has north at the top.

**Does the camera drift?** No script turns the control rotation while you walk. Everything that
sets it: right stick or mouse; R3's recentre (`BP_CameraControllerComponent.UpdateCameraRecenter`,
0.2 s towards the character's facing, only on that input); checkpoint respawn, level spawn points
and a teleport event (`BP_jRPG_Character_World`); super-jump pads (`BP_ShortJumper`); and
scripted look-ats (`BP_CameraLookAtControllerComponent`, which takes camera input away, turns the
spring arm, and sets the control rotation once at its start). The engine's own camera code is
compiled, so not readable.

**Direction words** (`[navigation] directions = camera | compass`): compass makes guide and the
scanner use the level's compass points. Sound pans stay camera-relative, since the stick is.

**Fixed cameras** (Lost Woods, `Level_Mini_CleasAreaOrange`, 2026-12-28): a `CineCameraActor` tagged `CameraOverride` films
the level. While `BP_jRPG_Controller_World.HasCameraOverride` is true, the game sets the control rotation from that view
(`UpdateControlRotationFromView`), so a turn is undone at once: eleven snaps in a row all started from yaw 108, and each
was announced as done. Now (`route::camera_fixed`) direction words follow the stick there even with
`directions = compass`, the turn commands say "Fixed camera", and facing says "Fixed camera, facing southeast": the way
up on the stick goes. The world map isn't one: turns worked there. Log: `camera: held by the game`. Not played yet.

**Snap camera to compass** (command, unbound by default): `SetControlRotation` to the nearest of
the level's 8 points from the camera's yaw, pitch kept, and says "northeast". Snap camera
left / right turn to the next point that way (`core::snap_point`; within 2 degrees of a point
counts as on it).

**The game's camera turns**: `core::CameraTurnWatch` reads the control rotation every 20 ms. A turn
of 30 degrees or more that has settled for 400 ms, with no look input from the player while it
moved (right stick past its dead zone as the game sees it, or any mouse movement, noted by a
low-level mouse hook that changes nothing), says the new facing. Not in battle, not across a level
change, not for the mod's own snap. Logged as `camera turned by the game`.

**Movement yaw.** `BP_jRPG_Character_World`'s `ForwardMovementAction` / `RightMovementAction` move
along the flattened yaw of `GetAimingRotation`, or of `CachedAimingRotation` while
`UseCachedAimingRotationForInputs` is set (`OnTargetViewAboutToChanged`: a view-target change with
the stick held; cleared when the input goes to zero or the view returns to the controller).
`route::movement_yaw` reads the same; guide, auto-walk, the ledge guard and the scanner use it.

The 8-way stick remap tried on 2026-12-11 was replaced by the above: the camera doesn't drift, and
a locked or remapped stick would have needed the keyboard handled separately.

Not checked in game yet: the snap, the north values against what a sighted player's compass shows,
and whether any game turn is missed or any player turn announced (a mouse that the hook misses).

## Ledges a jump falls short of (2026-12-24)

The caged chest in the Ancient Sanctuary (13137 62509 21573; the cage's locks were all gone): every route
ended under it, 3 m below. The way up starts at the bottom of the rope (12746 60494), goes by two mantles and
a sprint jump onto the platform by 12400 61800, a sprint jump onto an `SM_Mantle` ledge (11925 62275 21350),
then a jump to the next `SM_Mantle` ledge, 2.8 m on and 89 cm up (11925 62575), and walks round. That last one
was refused: a ledge low enough to land on was only tried as a landing, and the jump falls short of it.
`try_jump` now also tries `jump_climb` when a landing above a step's height is out of a jump's reach.

Offline: the chest is found from the rope's bottom and from under it, same routes in Flying Waters and the
manor. The game's own check (`leg` lines, below) had found every step up to the refused one.

**In play (2026-12-24): reached and looted.** Autowalk missed six times on the way, each time without the jump
rising. Two causes:
- Five presses came while the character was still climbing the ledge before (0.5 to 1.4 s in). `ready_for_jump` now
  stands still until the game would take a jump: `CanJump` and `IsCapabilityAllowed(2)`, as its own script asks, and
  ALS's MovementState and MovementAction. With it, autowalk did the whole climb at the first try.
- The sprint jump was pressed as the feet left the edge: falling began 33 ms after the press. It happened again with
  the jump assist. The game ran at 30 frames a second, 21 cm a frame at a sprint, and looked 30 cm ahead.
  `takeoff_lead` now looks two frames' run ahead when that's more. Not tried yet.

### Exact copies of whole levels (2026-12-29)

`assetdump solid` (`tools/assetdump/Solid.cs`) reads a whole level's collision as the game has it, with no hand-set box and no
list of names. Stone Wave Cliffs takes 13 s, all 65 levels 4.5 minutes, none failing. What the scripts below it replaces got wrong:

- Things left out by name: anything with "foliage" in it, so 842 solid lanterns at Stone Wave Cliffs.
- Blueprint defaults looked up in one Blueprint only, not its parents. `Solid.cs` follows the templates all the way.
- Whether a thing blocks was guessed from the word "NoCollision". Now the profile is looked up in the game's own settings
  (`DefaultEngine.ini`) and asked whether it blocks a Pawn. A mesh set to its default collision uses the mesh's own.
- Capsules, balls, plain boxes and volumes weren't placed at all.
- Triangles were found by looking for bytes that seemed likely. Now by the fixed fields the engine writes round them.

In the box of the old Stone Wave Cliffs copy that's 1,302 solid things more. Many meshes reported as "no shape" before really have
none (`nordic_beach_rock_formation_lod0_uknnejkmw`): they are only drawn.

Checked against the game's logs (`assets/levels/spots.cpp`, surfaces straight above and below; `centre.py`): of 2,365 floors
measured at the middle of a square on four stretches of ground, 2 are more than 20 cm off, and both are places the player was, not
floors (one standing against a rock, one 6 m up). The old copies had 7. Of 672 things the game's checks met in all logs, 649 are
in the copies by name and the other 23 are the ground, which is read apart.

Every run writes `report.txt`: what couldn't be read is counted there, not dropped. Known gaps: walls drawn along a curve
(`BP_SplineInvisibleWall`, 129, only in the Monolith's climb), zones of the world map, a few broken hulls, and things hung on a
socket. What the files can't tell: people, enemies and platforms on the move, what a player has already broken or opened, and
which story layers are on (the layers are listed, but the story decides).

A floor in the right place doesn't prove a route. For that, the test build writes its live map to
`paintedaccess\dev_map_<level>.bin` after a survey (`dump_map`), and `assets/levels/live.cpp` asks the copy the same questions
(`world.h`: the copy, asked the way `Probe` asks the game). Played 2026-12-29 at Stone Wave Cliffs, 100,379 squares:

- squares exactly alike: 99.17%; floors in both: 99.26%, 592 only in the game, 282 only in the copy
- walking steps with the same answer: 383,999 of 384,063 (99.98%). It was 99.92% until the copy knew the level's second low
  passage: most of the rest was one rock beside it.
- drops: 15,206 of 15,208 the same; jumps 11,969 of 11,971; climbs onto ledges all 7,358; small landings all 2,910; gap jumps 784 of 803.
  13 of the 19 gap jumps that differ turn over when the edge is felt for 10 cm sooner or later

Two things the older simulators lacked: simple shapes are full inside, so a line that starts in one hits at once (`solid.bin`);
and characters' own capsules have to be left out, whatever their profile.

The longest route of that play (from the entrance flag to a mark 414 m off) ended partial in the game after 28.8 and 40.5 s. On the
copy (`route.cpp`, no limit on range or places): found, 748 m, with a drop, two grapples, two ropes and a climb. 121 s on unknown
ground, 4.1 s on the map that made; 142,570 squares are 15.8 MB. Not walked in the game yet.

Listing the solid parts of nine 16 m patches took 6.9 ms there (650 parts): cheap enough to compare a saved map with.

### Ready-made maps (2026-12-29)

`assets/levels/made.cpp` goes everywhere in a level on its exact copy and writes `<level>.map` (`core/ready_map.h`): floors, checked
steps and jumps, every other check a second time round still asked (`NavGrid::note_facts`), and each solid thing with the ground it
bears on. `dev/build.ps1 -Deploy` copies the maps to `paintedaccess\maps`; the installer doesn't have them yet.

- `ui/ready_file.cpp` reads the level's file on its own thread. `ready_attach` puts it under the walking map (`NavGrid::set_ready`)
  if it was made for this body. Zones that send the player back
  are looked at in the game instead, and low passages once they've loaded (the map has them too: `solid` reads the crouch boxes; without
  them the way to the mark below was 1,146 m long instead of 748). Nothing for Esquie.
- `Recall` (navgrid.cpp) answers the planner from it. Ground forgotten on top of it (`forget_columns`) is asked of the game.
- `ready_frame` compares one 16 m patch at a time, nearest first: parts by actor and component name. Not found twice, 3 s apart,
  within 50 m: gone, and its ground is looked at in the game. Moved over 30 cm, or solid and not in the files: the same. Every
  patch that close is compared again every 10 s. Farther than 50 m, missing says nothing: it may not be loaded.
- A thing the map knows that unloads isn't taken for gone any more until it's found missing close by. In the play of 2026-12-29,
  1,863 things "went" at once and their ground was mapped again.
- With one in use, searches go up to 1 km and 1,000,000 places, and the quick look in big squares is skipped for a target on it.
- Left out: untouched land, i.e. the one height most of a level's land has exactly, 10 m and more from anything shaped (80% of
  Stone Wave Cliffs' land, the sea bed). Reached, it's mapped in play.
- Not in it: doors, platforms and other things of the story as they are later. The files have the level as it starts.

First play (Stone Wave Cliffs, 2026-12-29): the map was read in 1 s, the things in it were found by name (44,856 matches in 418
patches), nothing differed. The long way to the mark "bonk" still came out partial, after 58.6 s and 3 million checks:

- The game had 37, then 31, of the level's ropes, grapples and walls loaded; the last rope of the way wasn't. The offline test had
  used a list pieced together from old logs. Now `assetdump solid` writes `points.tsv` (grapples, ropes, handholds, jump spots, doors:
  the places agree with the game's log), the map holds them as ways across, and `add_far_links` gives the search those that aren't
  loaded and are over 30 m off: as last seen this visit, or else as the level starts. A rope that starts rolled up costs 100 m more
  the way it can't be used yet (`Link::unsure`). Link numbers now stay the same as things load and unload; they were places in a list,
  and a route followed across a change could have meant another link.
- With the way cut, the search went out over the sea bed the map leaves out, square by square in the game. The map now says at what
  height that ground lies, and searches don't go onto it (`skip_bare`), unless the player or the goal is there.
- Doors aren't known until they load: a closed one far off still looks like a wall.

Second play, the same day, with those fixed: autowalk went the whole way to "bonk" (about 750 m: drop, grapple, rope, climb, grapple,
rope). The route was found in 5.4 s, with 43 of the 50 ways across not loaded, and in 2.6 s when asked again after a battle; new
routes along it took under 0.1 s. Three times it was held up at a step (47, 20 and 23 cm) and got on by jumping. One thing differed
from the files (a free aim target that was gone). Frames over 16 ms were no more common than before the ready-made maps.

Size: the first file was 35.5 MB. Now 4.4 (Esquie's Nest 3.0, Yellow Harvest 3.1), with the same ways to bonk, back and on to Flooded
Buildings. `ReadyMap::pack` tells things by their place (a step goes to the second floor of the next square), in whole centimetres, and
`ui/squeeze.h` compresses that with Windows' own LZMS. The maker rounds floors to the centimetre before anything is checked on them, so
what the mod asks later is what was asked then. About a third of what's left is the keys of the other checks, 40 bits each: 32 would
give a few wrong answers a search. The size goes with the ground that can be reached (12 to 13 bytes a square), not with the things on it.

Second level, Flying Waters (2026-12-29, made in 99 s, 2.7 MB, not played yet): only things in no story layer, or in one that is
`Activated` at the start by the level's file, go into a map (`layers_on` in `assets/levels/world2.h`). In each logged visit just
those were on as the level loaded; the 14 area layers never were, `DL_Goblu_06DestroyedBoat` with its rocks over the Intact Mine's pillars among them. The way
over the pillars to the chest at -115404 26064 10729 is found in 0.04 s: five sprint jumps and a drop. Of 73 spots the player
stood on in the logs 71 are reached from there; the other two are where a battle had just ended, on ground closed off from
the rest.

First play there, the same evening (log `logs/paintedaccess-flyingwaters-ready-2026-12-29.log`): the map wasn't used at all. As the
level started the game held the player to a walk (`MaxWalkSpeed` 175), and `ReadyMap::fits` wanted 350, so it was turned away for the
whole visit; live, the search took 23 s for part of the way. Now the speed isn't asked for: ground is the same at any speed, and only
its jumps are left alone while the speed differs (`same_speed`), so it also works with the walk key on. And the player had come in at
-150675 35525 9090, which the map didn't have: down to the rest there's a way, back up there none, and the maker had only started from
ropes, grapples, walls and the chest. `assetdump solid` now also writes arrival points (`BP_jRPG_MapSpawnPoint_C`, "spawn") and exits
(`BP_jRPG_MapTeleportPoint_C`, "exit", the same boxes as the mod logs), and `made.cpp` starts from each arrival point and keeps out of
exits as routes do. Without the exits the search went out behind the entrance, over the rocks and 90 m down onto an empty floor: 1.5
million places in place of 40,000. Stone Wave Cliffs in the small format, the same evening: as before (bonk in 5.5 s, arrived everywhere).

Story layers that go away: `BP_ConditionalDataLayersManager` switches layers by story flags as the level begins, after that log line. In
the files a wall of giant mushrooms (`DL_Goblu_Conditional_DeactivatedAfterMaelleUnlock`) shuts the way on from Noco's Hut, and is gone
once Maelle has joined. `assetdump solid` reads what each level's manager takes away ("goes away later" in report.txt), and such things
are left out of the map: one still standing is new to the comparison within 50 m, and gone round. Kept in, it would cut the route for
anyone past it, since what's far off isn't loaded to be found missing. Layers switched by other scripts aren't known.
The same spot had a second one: `BP_InvisibleWall_NavModifier` with a condition (there the flag `NID_MaelleUnlock`) loses its collision
once the condition is met. `solid` marks those "later" in things.tsv, and the map leaves them out too. Other solid things with a
condition are named in report.txt.

Checks on both remade maps (Flying Waters 3.5 MB, Cliffs 4.4 MB; installed 2026-12-29, not played yet): `assets/levels/joined.sh <level
folder> <map>` asks for a route between every two arrival points: 56 of 56 and 90 of 90. From the entrance the player used, the pillar
chest is 639 m off (0.7 s) and 71 of the 73 logged spots are reached.

Played the same evening (`logs/paintedaccess-flyingwaters-ready2-2026-12-29.log`): the map is in use from the first second, the whole
way to the pillar chest was found in 2.1 s and walked to the end, then on to Lumieran Streets. What held autowalk up was its own
steering, fixed but not played yet:
- Standing jump with floor right to the ledge's foot (-133525 23375; also -145125 35825): it waited for an edge that never comes.
  Held still 0.3 s against it now counts as the edge (standing jumps and jumps that end in a climb only).
- First pillar: a short run-up counted as done at the take-off itself, and the jump was pressed at 250 cm/s away from the gap.
  `core::run_up_reached`, `core::moving_away`.
- Wedged on a 47 degree rock (-139901 19463): pushes to either side and back for 0.5 s each, where there's ground, before the way is
  looked for again (`start_nudges`).
- Mantle at -145275 36025, 100 cm up: jumped 99 cm three times and the game never climbed; why isn't known. A ledge that failed now
  costs extra itself, so another is taken.

#### A check every map has to pass (2026-12-29)

`assets/levels/all.sh <folder>:<level>...` makes maps and checks them side by side; `check.cpp` does the checking. What the map
leaves open, the exact copy answers as the game would. It checks: arrival points reach each other both ways; everything the scanner
lists ("goal" rows of points.tsv) is reached; squares the game planned routes over and spots the player stood on, from all logs
(`truth.py`, not from battles: their stages are closed off), are in it; ropes and grapples as in the logs; no ground far from
everything; what the reader couldn't read.

What it found at once: the hardest jumps are tried from 20,000 places in a survey at most, and the maker had that limit too, so big
levels' maps lacked them (the pillars to a chest at Stone Wave Cliffs). `PlanRequest::last_resorts` lifts it for the maker only.

Played in Yellow Harvest the same evening (`logs/paintedaccess-yellowharvest-ready-2026-12-29.log`): no differences, all climbs and
grapples taken. Four faults found there and in the Cliffs' sea bed, fixed the same night:

- Searches of 11 s: the game was at its walking pace (`DesiredGait` 0) after a flag or a battle, `read_limits` gave 175 for running, and
  `same_speed` turned down every jump in the map: 12 times the checks. That pace doesn't count now, except for guide.
- Down onto the sea bed through a crack by an invisible wall (175 22325): `drop_ok` tried the whole body only on drops over 30 m. Now
  from 4 m.
- `made.cpp` set out from where each way across starts. 8 of the Cliffs' 22 grapple starts lie inside an invisible wall, and the
  search came out on its far side. Now from arrival points first, then from where ways land.
- Autowalk: gave up 0.1 s after a way out was found (`stuck_plan`); a jump pressed while wedged in a crack is ignored, since the game
  counts that as falling (nudges after 0.9 s); a sprint jump 75 degrees off its line with 30 cm of run-up can't land (another way).

The maps after that:

- Yellow Harvest (3.6 MB): passes. 28 of 28 things, 1,908 of 1,908 squares, 47 of 48 spots (the other was on a climbing wall).
- Flying Waters (3.6 MB): 81 of 81 spots, 63 of 75 things, 2,286 of 2,339 squares. Seven enemies stand far outside the level, others are
  shot or hang in the air; not each looked into. The objects "new" in play are a layer switched on after Maelle's unlocking.
- Stone Wave Cliffs (4.5 MB): sea bed down from 124,000 squares to 28,000, the pillar chest found from the map alone. 80 of 94 things: two
  chests and an enemy are behind the painted boulder at -26188 4628, others are shot or in the air; one chest at -39382 9255 -3678
  and one at -37500 13330 -775 not looked into. 113 of 118 spots, the rest in mid-air. 3.5% of the ground is far from
  anything, round -45900 27800 -2234, not looked into.

By part, squeezed: squares and heights 32%, steps 10-13%, jumps 3-7%, other checks about 40%, objects 7-16% (`parts.exe`).

The other checks stay in (the user's decision, 2026-12-29). Without them the files are 2.0 to 2.8 MB, but over 12 routes some 207,000
questions went to the game in place of 3,000 (`lean.exe`, `try.exe`). In play the search from Yellow Harvest's entrance flag to the top
one ran out of its 15 s twice (`logs/paintedaccess-yellowharvest-nochecks-2026-12-29.log`); with them it took 4.2 s. Autowalk went
from the middle flag to the top one without being held up once, past both places where it had stuck.

### Spring Meadows and Gestral Village (2026-12-29)

The first two maps made for levels already played but never looked at offline. The check found the start of Spring Meadows cut off
from the camp, one way only. Three faults, all in the mod's own rules too. Played the same evening: through the window and up the rope by autowalk.

- `floors()` looked past five surfaces at most, 60 cm at a time inside something solid, while the column counted as seen the
  whole 33 m down. Under rocks and roofs the room below was never found once the ground above had been looked at: 682 squares round
  -15747 13425 (`hole4.exe`). Now `kFloorLayers` (60), the whole height.
- `drop_ok` swept the body 15 cm above the ground it leaves, at the column's middle; `floors()` tests it a step up, and up to 20 cm
  aside. On rubble by a pillar (-15625 13825 -110) it could stand but never step off, so the way through the window into the
  ruined house led out only. When the first sweep fails it now tries from where the floor check stands.
- Ropes answered within 100 cm; the trigger's 75 cm and the body's 35 make 110 (`kRopeReach`). In the house the foot of the rope
  (-16085 12921 -110) is behind the wall's face, 104 cm from the nearest square.

What's rightly not reached: the chests behind painted boulders (three in Spring Meadows, two in the village), and the village's chest
at -3630 13826 1682, behind crates to be smashed. The mod looks there live once they're gone. Tools: `oneway.exe` (where one side
leads to the other and not back), `edge2.exe` (a picture of what each side reaches), `fit.exe` (where a body fits, and what's in its way).

**In play** (`logs/paintedaccess-springmeadows-village-2026-12-29.log`): long routes in 0.8 to 1.9 s, but one took 8.1 s on the
rubble below the window. `BoxOverlapComponents` leaves out some parts: `Plane56`, a sheet over several patches, was found from one
and missing from the next, so 133 squares were forgotten every few seconds; pieces of `BP_Spline_Fences` too. With all those
squares forgotten the offline search asks 25,468 questions, not 5,281 (`forget.exe`). Whether the fence pieces are really there
isn't known. Now a part not found is asked itself first (`Absent`); the log says how many were left out. Not played yet. Autowalk
also slid back twice on that rubble (from about -16075 13975 -674 and -15875 14075 -441), cause not found; the log now gives the
spot at every "made no progress".

#### Thirty smaller levels (2026-12-29)

`assets/levels/simple.txt` (folder, path) and `simple.sh`, four at a time. 28 installed, not played with their maps. Against the
logs: Ancient Sanctuary 994 of 999 floors, 12 of 12 ways, 36 of 36 spots; Esquie's Nest 1254 of 1263, 10 of 10, 83 of 84; the camp
83 of 84. Looked into:

- Ancient Sanctuary: 13 of 41 things not reached; the lower area is behind the painted boulder at 19785 50343.
- Esquie's Nest: the entrance side is cut off by `BP_NPC_EsquieGuardianGestral`'s CollisionBox, solid in the files.
- The Small Bourgeon: the chest starts outside the play area (`LS_BourgeonReward` moves it).
- `SmallLevel_DoorMaze_Blockout` (chroma doors, three chests) and `SmallLevel_Sirene_MusicHear` (a music door and a gatekeeper) come
  in separate parts. Taken to be the doors, not traced.
- Held back as `*.map.held`: `Level_Small_EsquieRealCousin` (28% of its ground far from anything, 37 sprites' shapes not read) and
  `SmallLevel_SimonArea` (54%; its arena is 4 km below the entrance).

**Ancient Sanctuary and Esquie's Nest in play** (`logs/paintedaccess-sanctuary-esquienest-2026-12-30.log`): no part came and went
any more. Four faults, none of them the maps', fixed:

- `held_up` took the clock set at the end of a search, a moment after the frame's `now`, for ages ago (unsigned), so autowalk
  stopped as it got its route.
- At 18266 36896 22585, a 39 cm step of gestral parts beside a rock, only the first stall tried a jump, and pushing sideways had
  used that up. Now once per place, at any stall.
- `widen_search` began the wide search and, with "no way" already said, the old answer was given in the same frame.
- The survey's 160 m: the way to the Catapult Sakapatate 63 m off goes just past them, so `rules_out` said no way. `survey.exe`
  repeats it to the place (15,033). At 300 m Spring Meadows had such a case, so on a ready-made map there's no range now, only 60,000
  places; what's past those isn't known.

Played again the same morning (`logs/paintedaccess-sanctuary-retest-2026-12-30.log`): the Catapult Sakapatate reached, past the step
without a stall, no false "no way". The first search took 5.6 s, nearly 5 of them supposing 108 crates gone; on a ready-made map it
now looks further off first (not played yet). It snags for 4 s at the mouth of the crawl at 14705 41948 22627, both times, and frees
itself; left as it is.

**The rules number** (2026-12-30, format `PAMAP004`): a map says which rules its ground and steps were judged by (`kMapRules` in
`src/core/ready_map.h`, now 1; the comment there says what raises it). A map that no longer fits isn't used and the log says so
("isn't used, it's out of date"); the ground is then looked at in the game, as in a level without one. Nothing is spoken.
When a change can only touch some levels, `kLevelRules` names them with the new number and the other maps stay good
(`map_rules_fit`); otherwise `kOldestMapRules` goes up as well and all are made again. How players get them: docs/releasing.md. A test keeps the sum of a small made-up level's map, and fails when many of those rules change in
`navgrid.cpp`; what `Probe` asks the game isn't covered by it. In `assets/levels`: `stamp.exe` put the number on the maps made before
(nothing else changed; the old files are in `maps-before-number`), and `again.sh <folders>` makes maps anew beside the ones in use
and says whether they come out the same.
Before the number went on, 26 of the 35 maps, all the big ones among them, were made again under the rules of that day and came out
the same; the other nine were made by the same program in the same hour. The test caught changes to the body's height off the ground, the
knee height at drops and steps, and the lift of a jump, but not one that took a tenth off how far the longest jumps go: with such a
change, use `again.sh`.

**The last levels** (2026-12-30; `states.sh states.txt` in `assets/levels`): 11 maps, 21.6 MB, checked offline, none played. Things
reached of those listed: Old Lumière 50/59, Lumière act 3 82/99, the Manor 31/36 (its epilogue 21/37, 33 from all arrival points), Red
Forest 11/11, Clea's Tower 8/8 and its entrance (nothing listed), and the beach by game: wipeout 2/3, onlyup 14/14, race 2/2, climb 1/2.
The states are told apart by layers named in the level files; only Lumière act 1's have been seen in play. Without a map on purpose:
the world map (riding moves differently, and the reader knows no rough ground or water), the raft game, and Lumière between acts 2 and
3 and in the epilogue. Ground inside boxes that send the player back is left out from here on; Verso's Draft was made before that.

**Twenty-two more levels** (2026-12-30; `new.sh act2.txt` in `assets/levels`, results in `new.txt`, time and most memory held for each
step): 17 maps made and checked, 34 MB, kept as `*.map.held` and so not installed; none played. No map: The Barrier has no ground
or arrival point (a cutscene). Four spread without end and were stopped: Visages (two untouched land heights, 5607.81 and 4619.53,
and `made` leaves out one), Sirene (from the last arrival point a drop at 31225 -25125 20149 leads onto a floor at about 201 m up that
goes on for hundreds of metres; what it is isn't found yet), the first Monolith floor and the Monolith climb (cause not looked into).
Reading a level from the packs takes 2 to 20 s and up to 5.6 GB, making the map 0 to 270 s and up to 1.1 GB. Two maps made from the packs
again, the camp's and the village's, came out the same as the installed ones.

**The four that spread** (same day): they stand over or among huge level sheets (a sea of cloth, the ground under a city; Sirene has
seven and more, up to 6.9 million squares each) and wide uneven land with nothing on it. `FAR=<m>` for `made` (third word in `act2.txt`,
80 for these four) leaves out ground further than that from anything known (arrivals, what the scanner lists, ways, exits), and the
sheets (one thing or the land, over 25,000 m2 at one height) past 60 m. At 150 m the first Monolith floor reached no more than at 80 and
took 28 MB instead of 3.6. Where the making stopped, the map says so (format `PAMAP005`: a border of places, and a list of bare heights
in place of one): without it the search asked the game 2.3 million questions there on Visages, and with the floor simply taken out 9.9
million, as every edge looked like one to jump from; with it 17,689. The old maps were converted (`stamp.exe`) and come out the same when
made again; only the village's now also has its bare height, 0, which used to mean none. `check` also counts what's reached from all
arrival points together: Visages 68 of 70, Sirene 60 of 79, first Monolith floor 44 of 46 (from one), Dark Shores 17 of 17, Frozen Heart
72 of 78, the Reacher 53 of 80. None played.

Zones that send the player back (`BP_DeadZone_C`) are in Forgotten Battlefield, Monoco's Station, Frozen Heart and Clea's Workshop, and
`solid` now writes them ("fall" in points.tsv, not used by `made`). In play only a map's squares with ground in one are looked at in the
game; the Workshop's, 800 m across and below the level, would have had its whole map refused.

**Rides and the maps** (same day; the four levels' held maps are remade, the old ones in `before-rides`; none played): the map maker knew nothing of rides, and took
their walls for permanent. The scripts put those up only while a ride moves (`SetInvisibleWallsActivated`, `ActivateInvisibleWalls`; off
at BeginPlay and at each end). `solid` now leaves them out and writes `ride` points, whose ends `made` starts from and `check` rides
between. Reached then: Reacher 79 of 80 from one start (80 with the painted boulder broken), was 53 from all; Sirene 74 of 79, was 60
(left: four shooting targets, and an enemy 3.6 m off); Clea's Flying House 83 of 92, was 55; Verso's Draft 154 of 179 (was 145 of 193; its own grapple
points, a child class, counted as things to reach and weren't read as ways: 14, read now). What's left there is mostly shooting targets.

**Jumps thrown away** (same day): Sirene's map first came to 30 MB. `NavGrid::set_tried` drops every remembered try past 300,000, right
for play, but `made` lost them halfway and stored each jump's raw answers instead (9 million). It keeps them all now
(`keep_all_tries`): 12 MB, reaching the same. No other map kept so far shows it.

**Lumiere, act 1 by day** (same day, held, not played): its layers are all off in the files, turned on by the story, so the state is
written by hand in `exact/layers.txt` (`layers_on` reads it): 3.9 MB, 50 of 53 things reached, made with FAR 80. The file is named
`.act1.map.held`: a level the story rebuilds has a map per state, `<level>.<state>.map`. `map_states` (`ready_map.cpp`) lists the states by
the data layers that must be on and off, `choose_map` (`nav_route.cpp`) asks `DataLayerManager` for those active, every 2 s until one
fits and every 10 s after, and logs them. Act 1: `DL_Lumiere_Act01_00SetDressing` on, `DL_Lumiere_Act03_00SetDressing` and
`DL_Lumiere_ACT03_OperaClean` off, by the rules in the level's `BP_ConditionalDataLayersManager`; day and festival share the map (of
the solid things 27957 are in both, 3160 only by day, 906 only at the festival). No state fits: no map. `WorldDataLayers`'
`RepEffectiveActiveDataLayerNames` was no use: it has only what's on from the start. Played the same day
(`logs/paintedaccess-lumiere-act1map-2026-12-30.log`): state "act1" at once, kept through the switch to the festival, slowest route
340 ms. Act 3 not seen yet. Autowalk stuck twice (about 7 s) at 6159 -28329, between a flower pot and a crowd's invisible post: about
65 cm between them, and the body check takes 0.9 of the capsule's radius, 63 cm across, where the body is 70. That's the rule for live
ground too, not the map. Pushed free, it went back into the same gap; only the second time round did it take another way. The 1.5 m mark that keeps the next route away from a stall is set
only when no push was started (`start_nudges` returns first, since 2026-12-29), so the first stall left none.
**Fixed** the same day, not played: the first stall leaves a light mark (`kSlightPenalty`, worth a way round up to about 30 m longer),
and once pushed free it plans again; the second leaves the full one (about 120 m). Marks cost, they don't shut: with no other way it
tries the gap again and gives up at the third stall. They last until the level is left or mapped afresh. On the offline copy the route
from the flower pot now goes round, 37 m instead of 29, as the one that worked in play.

**Why 0.9** (looked up 2026-12-30): the floor check had it first, reason not written down (likely slack: a full-width capsule beside a
wall touches it, and a touch counts as blocked). The step check took it over on 2026-12-15 so that both agree. It was to stay until a
stall showed a gap of 63 to 70 cm slipping through, and then both be widened together. This stall is that case. Not done: every map
would have to be made again.

Same day, Ancient Sanctuary and Stone Wave Cliffs with maps in format 005 (`logs/paintedaccess-dungeon-maps-2026-12-30.log`): no
differences found, no stall, slowest routes 1.4 s and 4.4 s (1070 m). The mime is at (151, -4543, 4878), 59 m
east of Maelle, 25 m past Florian. His layer (`ACT01_NPCs_WalkInLumiere`) goes when the quest `TheExpeditionFestival` starts.

#### What a script can change, in all 65 levels (2026-12-29)

Every asset (100,791) searched for the names that switch layers (`assetdump grep @<list>`; results and `sort_levels.py` in
`assets/levels/switching`). Layers are switched by `BP_ConditionalDataLayersManager` (34 levels), battles, the world map's enemy
zones and three cutscenes (`CS_TheSirene`, `CS_NocosDeath_P2`, `CS_MirrorRenoirRound2_V2`). Nothing else among the assets; the
game's own C++ code can't be searched this way. A manager's rule: condition true, its layers go on, loaded or off; false, the
reverse, but only with `InverseActivationsWhenConditionIsFalse` (9 managers). `solid` doesn't read that reverse yet.

Levels where a layer with much solid in it comes or goes, so one map can't fit every visit: Lumiere (18,128 things for act 1,
16,961 for act 3), Gestral Beach (one layer a minigame), Old Lumiere, the Manor (epilogue), Forgotten Battlefield (only goes),
Clea's Tower (one battle), Red Forest (four states). In the others with a manager it's a few dozen things at most, which the comparison finds.

Things that move or switch by themselves: chroma doors, portcullises, lifts, jellyfish, the locomotive, crushing walls, bridges and
buttons, 1 to 21 to a level. Crates, barrels and pots are in some 26 levels, and one still whole is in the map as the files have it.

In the log: `ready-made map of ... read`, `the ready-made map is in use`, `ready-made map differs: ...` with names. Many missing
things right after loading would mean the names or the loading distance aren't as assumed.

### Why the copies kept disagreeing with the game

Three times a route was "found" offline and not in the game: the mine balls, the mirrored OBJ shapes, and
this. Each time the copy was wrong without anything saying so. Here `cook.py` took junk near the start of a
mesh file for its collision: numbers like 1e-44, so the shape was a speck. 798 placed things in the Sanctuary
were specks (721 of them `SM_Rock_Goblu_J_Medium`) and 1862 in Flying Waters; the manor had none. A first fix
for this chest (climbs at angles between the eight directions) was for a route through a rock the copy
lacked. It was taken out again.

- `cook.py` skips shapes under 3 cm; `inst.py` prints HOLES IN THE COPY with what has no shape.
- `Climbable_Prop` SM_Mantle pieces are solid (the game's check stands on them); `inst.py` had them as
  climbable only, so there was nothing to stand on.
- At the climb: 39 of 136 spots matched the game's highest surface within 20 cm before, 136 of 136 after
  (`assets/levels/ancientsanctuary/cage_live_2026-12-24.txt`).
- Still without a shape: some trees (315 beeches in the Sanctuary), crates, boards, small props. Their
  collision isn't a triangle mesh, or isn't found.
- **Before calling a route found from a copy, compare the copy with the game there**: spot lines, and `leg`
  lines (`leg x y z tx ty tz label`), which have the live planner plan each step and log how far it gets.

The Sanctuary's lower area (chests at 25430 49920, 30800 56670, 34535 58940 and 33972 53515, and the flag at
23770 52940) is behind the painted boulder at 19785 50343: with it in the copy, no way; without, a route.

## Route searches while riding: wide squares, two maps, no restarts (2026-12-27)

In the log of 2026-12-27 many searches on Esquie ran out their 15 s. 50 cm squares for a body 5.6 m wide, checks 2 to 5
times dearer than on foot, a search begun again whenever the player had moved, and the map lost at every mount.

- **Squares of 150 cm for him** (`kRideCell`). Between such centres a floor can rise far more than a step, so
  `Planner::follow` (cells over 100 cm, `wide()`) looks at the ground every 45 cm or less and sweeps the body along it.
- **Two maps** (`g_other`, `swap_maps`). His is begun again if his skills or the zone rule changed, or if he was or is
  mounted standing in a zone closed to him. Bridges and a level change clear both.
- **No restarts**: past 15 s a search goes on if the player is on the move; off a partial route, or guide asked for again,
  the search behind it is resumed. A finished route is joined at the leg beside the player (`leg_beside`).
- **Timing**: `the search's time: ...` after a route that took over a second: checks by kind, and microseconds each.

Offline copy (`assets/levels/worldmap`; 426 of 466 floor heights from the log within 20 cm; zones aren't in it). Checks at 50,
150 and 200 cm: chest 34985, 7982, 5700 (the game's log: 34130 at 50); bridge 10754, 4934, 4390; unknown entrance 97289,
14679, 14111; Flying Waters from the south 26846, 5531, 4577. A search with no way to find: 1058250, 115671, 80294, ending
at the same place. At 200 cm one ride came out 145 m long against 121 m, so 150. A gap that only fits him between two
centres could be missed; none was in these rides. Played 2026-12-28, world map only: 43 routes, median 37 ms, at most 580.

## Routes lost to a far target (2026-12-28)

Yellow Harvest, guide to the climbing wall by the Expedition flag, some 300 m of way: down to the ground, round to the far
grapple and up. After the fall at 867 s that route was right (the grapple by the fall leads up to a ledge whose only way on
is that same drop). But then:

- The checked steps went all at once at 600,000 (`set_edge`), so a route planned again in 1 s took 27 and 37 s. Now
  2,000,000 (`max_edges`), and past it the half farthest from the last search's start goes.
- With the search out of time, the look past crates found the full way with no crate in it, and it was thrown away for the
  first search's dead end. Such a way is taken now (`g_past.open`), and a search out of time no longer sets off that look
  just because its route took more than a frame to straighten (`g_gave_up`).
- A regular check that ran out of time could put its partial route in place of the full one being followed. The route stays.
- Those checks took 4.3 s each, every 4 s. While one ran, autowalk didn't count as held up: it stood at a step for 40 s and
  never knew. A check doesn't stop that count now, and they come at most a sixth of the time (4 to 30 s apart).

Not played yet.

## Drops past short ledges (2026-12-28)

"Drop down, about 2 metres", and the player fell 6 to 8 m, autowalk too: the way down from the ledge north of the grapple in
Yellow Harvest is a row of ledges about a metre wide, and the usual pace (stick all the way, 350 cm/s, no sprint) carries past them. `core::run_off` works
out from the route, that speed and the level's gravity where that lands (742 cm there; measured 795 and 797). If
that's 2 m or more past the first drop, guide says both: "drop down, about 2 metres to a ledge, 7 if you miss it". Not played yet.

## The Chromatic Orphelins in Yellow Harvest (2026-12-28)

"No way found" from the Glaise's arena (floor 6900) down to their cave (floor 767). The way, as a walkthrough the user
pasted has it: climb the ledges on the right of the arena, drop down a deep shaft, turn left to the cave.

- **Ledges:** seven `SM_Mantle` pieces round 47092..47430 -21264..-20426, up to a plateau at 7120. Coming from the flag
  they are on the right (+y is right when facing +x). The planner climbed them already.
- **Shaft:** 62 m down, x 44650..46450, y -21850..-19150, through a hole cut in the landscape (the engine's visibility layer,
  `DataLayer`). From its foot it's 55 m to the Orphelins; the cave also joins ground walked early in the level.
- **Why it was missed:** the planner looked 30 m down past an edge (`band_down`), and only in the next column, where the
  rim is too steep to stand on. Now, where falls reset nobody, it looks 90 m down (`max_drop_look`) and up to 3.5 m out
  past such a rim (`try_lip`).
- **Seams:** looking that deep, a line slipped through a seam in the arena's floor and gave a 61 m "drop" (48375 -21825).
  Over `band_down` the whole body has to fit all the way down.
- Offline (`assets/levels/yellowforest`) routes are found from the arena and the flag, about 10 s each.
- **Played 2026-12-28, works:** up the ledges, off the rim, "Fell 63 metres" in one go (2.5 s, past the ledge 6 m down, no
  reset), then on foot to the Orphelins, 71 s from the first ledge route to the fight. The first ledge took three
  jumps and about 15 s (47600 -21600): the route kept a jump to the spot beside it while the player stood there.

Mistakes to avoid with offline copies: `assetdump land` gives heights without holes, so also run it with `holes` as the
last argument and cut those squares out; `CROP` drops everything outside it and makes false openings at its edge; plain
rocks can't be mantled, only Climbable ones. The south slope behind the arena's invisible wall is not the way.

## Guide into walls, and round and round (2026-12-28)

The player was led into walls and small corners, and round points they couldn't seem to hit. Six places in one log where
they stayed within 3 m for 6 s or more while guide gave directions. What was found and changed:

- To a target some 300 m off the regular new search took 4 to 10 s. By then the player had moved and it was thrown away
  ("timed search took ... route kept"), so guide pointed from beside an old route. `start_local` searches only to a point of
  the route some 15 m ahead and joins the rest on; all of it is searched again when that fails twice.
- `guide_aim` points up to 5 m along the route and never asked if the way there was clear. `clear_aim` does
  (`core::straight_way`, 5 times a second), and otherwise takes the next point or the route beside the player.
- A tight corner had to be met within 40 cm. `past_corner` also counts it once the player can walk straight on to the next
  leg.
- "Now: jump up the step" came only after 4 s within 2 m, and once per place. It's now 3 s of pushing the stick with no
  metre gained along the route, again every 6 s. Moves (jump, climb, drop) are named again within 2.5 m of the take-off:
  every 5 s, 10 s with the stick let go.

Not played yet.

## Battles: the route waits (2026-12-28)

A battle moves the party to an arena some 500 m off, and guide looked for its target from there: 16 searches in one log, up
to 116 s, none with a way. After one battle it pointed back at the arena, "northwest, 550 metres". `fight_frame` drops the
route at a battle's start (also in the transition into it) and looks again once nothing has held the player for 300 ms.
`battle::active()` alone isn't enough: it ends with the last blow, 5 s or more before the player is back. The survey waits
as well. If the target is the group just beaten (hidden by the game), "The target is gone." Not played yet.

## Esquie's Nest: the way back after a fall (2026-12-27)

On the high path to the journal (Reading Cube, 8370 -7455 -254) the player fell 16 m to the cave floor. The way back is
the climbing wall at 12557 788, the fallen column at 24000 -5000 and the grapple point the player had used (23105 -5249).
That point is 109 m from where they landed. The search looks 80 m round the start and the target when the target is
45 m off, so the grapple point was out of its range, and the route led to the spot under the journal's shelf.

- `widen_search`: a search that finds nothing and left ground out (`Planner::clipped`) goes on up to 200 m off, behind the
  partial route. That target keeps the wide range.
- `resume_search`: at the end of a partial route, or stuck on it, the search going on behind it is carried on, no longer
  begun again, with the bigger share of each frame, up to 60 s.
- A route more than 3 m overhead after a fall is dropped at once. Guide had pointed at it for 15 s, and the search got the
  small share meanwhile.

Checked offline on a copy of the level (`assets/levels/esquienest`: 1316 of 1361 floor heights from the logs within 20 cm;
the column a cutscene knocks over was laid in by hand). At 80 m it ends at the same spot as in the game; at 200 m it finds
the wall, the column and the grapple. That takes 84,000 places and 3.3 million world queries: at the game's rate of about
43,000 a second, an estimated 75 to 80 s of new ground, less what is mapped already. A height term in the estimate made no
difference to that. Not played yet.

## Esquie's Nest: ledges skipped, and Esquie 32 m too low (2026-12-27, not tried in the game yet)

From a play log (`logs/paintedaccess-esquie-2026-12-27.log`) and the level (`assets/levels/esquienest`, one map file;
`floor.py` and `f2.py` print floor heights, within 5 cm of the game's at the spots compared).

- **Climbs done without a jump.** A climb counted as over within 120 cm of its landing, across and in height, which
  is true on the ground under a 1 m ledge. The jump assist said "done" 1 m below (12 times of 17: `jump assist
  done` with no `mantle: jump pressed` before it), guide went on to the next move, and of two ledges, one over the
  other, the lower was skipped and the upper tried from the ground (`181 cm up to go`, three misses).
  `core::climbed`: the feet have to be over half the way up.
- **Esquie "no way found".** His body is at -2319; he's talked to from a platform at 855 (`InteractionRange`, centre at
  873). `set_character_goal` moved the goal across to that sphere but not up, so each search went through
  everything in range (15-20 s) and ended in the pool under him. `nav::talk_spot` is now his place for the
  scanner, the routes and arriving, when the sphere is 3 m or more off the body's height.
- The way up is the stairs from (25600, -2725, 300) to the platform. Beside them is a pool (floor 40), whose ledges
  are 100 and 85 cm high.
- Not changed: the survey stops at its 60,000 places nearly every time here (42 of 45 surveys, up to nearly 4 minutes),
  so far things stay "not known".

## Jumps at the limit, floors that move, falls (2026-12-24, not tried in the game yet)

Built for Gestral Beach's Wipeout; the course itself and its data are in [minigames.md](minigames.md).

- **Jumps at the limit** (`Planner::limit_jumps`): when a search runs dry, it tries a full sprint off every edge it has
  been to, at any angle, caught by the game's mantle: `ReachDistance` (70 cm) in front of the body and
  `air_mantle_max` under the ledge, with 97% of the full flight. Only onto climbable ledges, from 2000 edges at most,
  the nearest to the goal first. Nothing in the ordinary search changed: Flying Waters' 37 test routes and the
  Sanctuary's that ran are the same as before.
  Surveys try them too, from up to 20,000 edges (`kLastResortSurvey`): before, everything past Wipeout's beams counted
  as "no way" once nearer than 130 m. It adds about a third to a big level's survey (Flying Waters, 40 to 53 s offline).
- **The landing roll** (log of 2026-12-24, `logs/paintedaccess-wipeout-1.log`): landing more than 1.4 m below where the fall began,
  the game rolls the character the way they face (`ALS_CharacterBP` `OnBreakfall`, `RollAnimationThreshold` 140). The jump
  onto the third beam goes about 2.5 m past the planned landing; autowalk pulled back, which turned them in the air, and
  they went 65 to 86 cm across the beam and off, 5 autowalk or assist jumps out of 5. Where the route goes straight on for 3 m, it now
  keeps facing along the jump and lets go of the stick past the landing. ALS's source, from memory, only rolls with the
  stick pushed; not checked here. `in the air` lines in the log show such jumps and those at the limit.
  Since 2026-12-29 the search counts it (`kRollFall`, `kRoll` 3.5 m, a guess on the safe side: Wipeout's last wheel only shows it's more
  than 1.4 m): no floor in the roll's way costs 6 m of route, none beside it 3 m. Flying Waters' 37 routes and the tower's 28 are the same.
- **Lining up** (`core::approach_off`, 2026-12-29, played): where the last 2 m to a running jump's take-off come in more than 20
  degrees off its line (35 for a run's jump), autowalk goes back for a run-up in line with it, if there's ground for one. Decided once, 1.5 to 6 m
  before; not on wheels, platforms, in a race or for standing jumps. The log says `the way there is N degrees off its line`.
- **Keeping to the line** (`core::push_to`): one jump at the limit ran in at 79 degrees instead of 84 and fell. It pushes
  past the line by as much as the movement is off it.
- **The stick's dead zone** (2026-12-25, log `logs/paintedaccess-wipeout-3.log`; the fixes not tried yet).
  `IMC_Locomotion_Default_ALS` filters LeftX and LeftY each by itself (`InputModifierUserConfigurableDeadZone`,
  the player's `GetSticksDeadzone`, 0.2 as the game comes), so a push within some 11 degrees of an axis loses its smaller
  part whole. Autowalk's small corrections never reached the game: with the camera at 93 degrees every run went at 92 to 93,
  whatever the jump needed (87), and it slid off the third beam's edge. `core::through_dead_zone` allows for it in
  `stick_towards`. The upper end is taken as 1, which isn't confirmed. The player's own stick is filtered the same way.
- **Narrow ground** (2026-12-25): autowalk comes back to the strip's middle over 1.5 m (`core::along_middle`), and the
  walked trail is kept by the middle. Before, a walk along the edge taught routes the edge.
- **Corners of beams** (2026-12-29, log `logs/paintedaccess-wipeout-4.log`; the fix played since). With the dead zone
  allowed for, autowalk made all three beam jumps in both its runs, then fell where the sixth beam meets the seventh at a
  right angle: it turned 75 cm early, over the drop, and the route's corner, a map square's centre, led along the next
  beam's edge. `core::strip_corner` measures both strips at 1 and 2.2 m from the corner and turns where their middles cross;
  there autowalk slows down and turns within 20 cm of the spot. `narrow_corner_reached` (within 35 cm along the leg) also has to agree,
  on any walking point of narrow ground; it covers corners `strip_corner` can't measure, and never holds up one it can (tested together). In the offline copy it finds all four of Wipeout's beam corners.
- **Take-off from a round end** (2026-12-25): off the third beam, a press 10 cm before the take-off jumped, presses 13 and 17
  cm past it came after the feet had slid off. Floor too steep to stand on no longer counts as floor ahead, and
  `takeoff_lead` looks 2.5 frames' run ahead, not 2.
- **Wheels** (`BP_RotatingMesh_C`, `core::Disc`): the map's traces look through them and it gets the ring from its shape,
  read once by lines through the mesh. Its posts are left out. Upright ones (the Sanctuary's windmill) stay obstacles.
- **Crossing a wheel** (`core::disc_walk`): straight over the wheel to the spot of it that will be at the exit on
  arrival. In the wheel's own frame that's a straight walk, so its posts don't come across it. Autowalk steers by it, and
  guide's beacon points along it.
- **Platforms** (`BP_GPE_MovingPlatform_C`, `core::Slab`): a floor at each end of the way, joined by a `platform` link.
  Autowalk waits at the edge until it's coming in within 3.6 m, and leaves within 2.6 m of the far end.
- **Falls** (`BP_DeadZone_C`, `BP_GPE_GestralRace_DeadZone_C`): boxes that teleport the player to a spawn point. No ground
  in or under one; the ledge guard's warning there is the low one.
- **Balance tone** (`narrow_ground`, `core::across_narrow`): 16 lines round the feet at 80 cm, 20 times a second. With a
  drop on both sides and no railing, the strip that holds is measured across; over 130 cm wide it's silent. Along such
  a strip the ledge guard looks along it rather than where the stick slants (within 25 degrees).

## Level exits (2026-12-21)

`BP_jRPG_MapTeleportPoint` changes the map as soon as the player touches its `TeleportBox`
(`OnPlayerBeginOverlapTeleportBox` -> `ProcessChangeMap`); the world map's `_Interactible` ones ask
first. The planner took the box for open ground. At The Small Bourgeon (SmallLevel_GL_Zone_01) the
reward chest waits at -9619 6039, outside the play area, and `LS_BourgeonReward` slides it to
-6988 at the end of the quest; the route to it went through the exit (a 7 m box) and round the
outside, so autowalk left the level.

Now `NavGrid::set_exits` holds those boxes: a route stays out of them, grown by the body and 30 cm,
unless the target is inside; a survey reaches an exit and goes no further. Logged as `level exits
kept out of routes`. The user reports it works in game (2026-12-22). Not checked separately: whether
the area has another gap to the outside (then the chest still gets a route). `ConditionToEnterLevel` isn't read: an exit that isn't open yet
is kept out of too.

## Chests kept out of the way (2026-12-29)

The game doesn't mark a chest that waits for its scene. `assetdump grep BP_Chest_` over all assets: 15 scenes and a few scripts name
one. Most only show or hide it (`bHidden`, already left out). Two move it to somewhere else: `LS_BourgeonReward` (The Small Bourgeon,
from -9619 6039 100) and `IWS_SeaCliff_HexgaMoves` (Stone Wave Cliffs, from -29832 3283 -2183 to -31730 1803 -534).
`waiting_chest` leaves those two out by name while they're within a metre of where they wait. Things other than chests weren't searched.

## Rock crystals (2026-12-29)

The Hexga in Stone Wave Cliffs wants three Rock Crystals. Two are `BP_EnviroDestructible_Crystal_A` (-40732 -78 -5578 and
-43071 3443 -5120; both named after a barrel), the third is dropped by `BP_EnemyWorld_Rocher_HexgaQuest`. The crystals were left
out with the crates and barrels, whose class they share, so only free aim named them. Now `rock_crystal` makes them objects.

- Shot or struck, one spawns a chest at its place (`ChestSetup`), which carries the crystal's `ChestID` as its own ID.
- After a reload the crystal stands again, empty (its `InteractedStateAfterShot` does nothing; both were back in the 2026-12-28 log
  after all three were collected). `spent_crystal` looks up `ChestID` in the game instance's `InteractedObjects`, where looted chests are kept.
- They can be walked up to (the planner reaches both on the exact copy). When no way is known, one in sight still counts as within reach.
- Only this level has them among the 35 with an exact copy; the others weren't searched (`assetdump grep` doesn't find placed actors).

To check in game: they're listed and named, guide gets there, "in sight" agrees with free aim, and in a save where they're collected
the log says "crystal already emptied, left out".

## Far targets, curbs and drops onto hollows (2026-12-12)

"No full route" to grapple points (Lumière, 2026-12-12 log): both targets were 90-96 m away, the
search stayed within a fixed 80 m of the start, and each partial route ended right at that edge
(8004 cm out). Not grapples: distance. The range is now the target's distance plus 30 m (80 to
200 m).

It reaches round the target as well as round the start (`PlanRequest::in_range`), since 2026-12-20:
in Flying Waters an enemy 65 m off stood in a pit whose only way in is a grapple point on a platform
past it, 120 m from the start. Inside 94 m of the start the search found nothing (36,000 steps, the
whole range) and led to the nearest dead end, 41 m from the enemy. Each leg of the real way
(climbing wall, grapple point, the chest's platform, the grapple down, drops) was found in play on
its own. Target searches may take 120,000 steps (40,000 before); the time limits are unchanged. The
offline copy of Flying Waters doesn't reach this area, so the whole route is untested.

The drop after it, from (9275, -10725, 7687) to 7100: the drop log showed the landing column has
a street at 7684, rejected by the floor check because its standing capsule touched a static mesh
(`..._1885435395`) whose top is 12-15 cm higher in the next column, a curb or raised slab. Below it
the map had a hollow at 7100 under the Houdini street mesh. Two causes, both fixed:
- The floor check's capsule ran from 5 cm above the floor, so any curb within its radius rejected
  the floor. It now runs from a step up (45 cm) to head height, since the character steps onto
  anything lower.
- The drop check was handed the upper floor's height for its end point, so its lines and capsule
  sweep never went down the landing column at all. It now also needs a clear line straight down
  that column from knee height to a step above the landing floor.

Jumps are logged like drops now: each new jump place gets a block with the columns every 50 cm
from take-off to landing (`take-off`, `gap`, `lands`), to confirm whether a jumped gap is real.
The false jumps in the 2026-12-12 log looked like curb holes (one rose 42 cm, under a step) but
weren't confirmed.

## Stone Wave Cliffs: the pillars, and grapples off screen (2026-12-28)

- **The pillars** (log `logs/paintedaccess-seacliff-pillars-2026-12-28.log`, chest at -43681 5076 -3973, `seacliffwest` is the
  offline copy): tops 1.2 m across, 3 m apart, 14 m up. Every jump onto the first went over it. `limit_jump` planned a full
  sprint counting on the arms, but at that distance the feet are still 1.7 m above the ledge, and arms only catch what's above the feet.
  Now an arms jump is refused if the feet would be above the ledge even at the fastest take-off, unless the landing is long enough to
  run out on. Instead, `Waypoint::middle` marks a small landing: a run-up for the speed that reaches its middle, and `air_push` steers
  in the air, forward or back (500 cm/s^2, measured), to come down there. `ground_behind` keeps run-ups on the ground, and
  a slow take-off presses nearer the edge. Offline, 400 flights each at 30 and 60 frames with the start, line, speed and air
  control varied: all four pillar jumps landed and stayed every time. The simulation has no walls, so the last hop, down to
  the ledges under the chest, was only checked by where it goes.
  Flying Waters' 26 test routes and Gestral Beach's are the same as before.
- **Played** the same evening (`logs/paintedaccess-pillars2-2026-12-28.log`): every pillar jump landed, by autowalk and jump assist. The
  last hop failed: planned 3.2 m down to a ledge and up two climbs, autowalk left at 520 cm/s instead of 350 (why the character
  sped up past a run isn't known) and fell 10 m. The jump assist landed, once 40 cm under the ledge planned, and pressed six times for a
  climb of 264 cm (250 is the most). Since then, not tried yet: `pillar_hops` tries level hops from a pillar's top, only
  once the search is past where ordinary ways end or it starts on one. Straight onto the chest's rock, 400 of 400 offline. A run
  jump lets go of the stick while over running speed, and a climb out of reach walks to its take-off first.
- **Grapples need the camera**: `BP_GrapplePoint` drops a press unless `Grapple.WasRecentlyRendered(0.2)`. The character's
  facing isn't asked. Eight presses with the camera 112 to 115 degrees off did nothing; with it 21 off, the next worked, the
  character still 55 off. The first fix asked `WasRecentlyRendered` itself and got
  yes with the camera 161 degrees off, for a reason not found, so it never turned the camera (`logs/paintedaccess-grapple-2026-12-28.log`).
  Now it goes by the angle: in all logs no press with the camera 100 degrees or more off worked, and many up to 89 did. Autowalk
  turns the camera when it's over 30 off, and waits half a second.
