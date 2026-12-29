# Gestral Beach minigames

What the game's scripts and level data say (2026-12-24, Steam build 23765773). **Only Wipeout's first beams have been played; everything else is
from the data alone.**
"Worked out" is arithmetic from that data. The data and an offline copy of Wipeout are in
`assets/levels/gestralbeach` (gitignored): `inst.py` places the meshes, `b.ps1` builds `sim.exe`, and
`MOVING=1 ./sim.exe route legs.txt` routes the course (`WHEELS=0` for `inst.py`, so the wheels come from `moving.h`).
The other four each have a folder there (`volley`, `climb`, `race`, `tower`) with their scripts and tools.

One level (`Level_GestralBeach_Day`) holds all five, each in its own data layer. The world map has an entrance for each.
No unlock condition was found on the entrances, so when each can be reached isn't settled.
Only one course is on at a time, by the world map entrance used (`BP_ConditionalDataLayersManager`): `GestralBeach_1` is
Wipeout. The level streams out to 512 m, so a course's people are all loaded from its start.
Nothing has to be started first: the start Gestral's conversation only reads the objective's status
(`BP_Dialogue_GestralBeach_WipeoutGestral1`). On an early visit, with no log, the user scanned from several places and
found nobody; another entrance would explain that, but it isn't confirmed.

## Wipeout (finished in play 2026-12-29, with autowalk)

Rewards SkinGustave_Bikini and SkinLune_BikiniA. Objective `ReachTheFinalGestral`. Start (11003,-10399,1665), back to
(11893,-11189,1544) after a fall, last Gestral (9285,3414,1775). Any answer to its question gives the reward (from a
web guide, not checked in the scripts). The last Gestral is 153 m from the arrival point, 148 m from the respawn point
and 139 m from the start Gestral, with no condition or hidden flag in its data.
The scanner's 150 m reaches it a few steps in from the arrival point. It has
no dialogue character, so it's named by class: "Gestral Baby Main" (the start one "Gestral Sumo Main Wipeout").

1. **Beams 1-5**, about 13 m each. They're solid as a capsule 51 cm in radius (`CTF_UseSimpleAsComplex`), so about 72 cm
   across the top holds the player. Gaps 3.1, 4.3 and 3.6 m, worked out; the 4.3 m one is a jump at the limit.
2. **Beams 6-12**, joined, with sharp turns. One climbs 6 m.
3. **Three wheels** at 50 degrees a second (7.2 s a turn), all to the right (played 2026-12-29; the second lies upside down). Rings from 82 to about 480 cm out, floors at
   1872, 1876 and 1872, level with the last beam. 0.6 to 1.2 m between them. The first and third have 16 posts near the
   rim, 1.84 m high with about 107 cm between, turning with the wheel. Each has the game's own looping sound at its
   middle.
4. **Two bridges**, 5.7 to 6 m apart, worked out: caught by the far edge (a jump at the limit).
5. **Moving platform**, about 7 m square, tilted. 24.9 m in 5 s and back, easing in and out, never stopping. It's
   2 m off and 40 cm up from the bridge; at the far end the still wheel is 3.6 m off and 3.7 m down.
6. **Still wheel** (`SM_Wheel_E_01`, middle 10968 4171, 4.1 m in radius), then a 3.7 m jump to the finish planks. It's a spool: the top at 1740 has a
   hole about 1.1 m across in its middle, and under it is a second disc at 1242. From there there's no way on: the planks are 4.4 m
   higher and the top is 4 m overhead. Falling off is the only way out, back to the start.

The fall zone (BP_DeadZone, its box scaled by 200) covers about y -32824 to 25168, up to z 1170: the whole course.

**The wheels, played 2026-12-29** (`logs/paintedaccess-wipeout-5.log`): autowalk crossed the first, got onto the second, and
fell off the jump to the third. A wheel turns the camera with whoever stands on it, and walking on it works as on still
floor. A jump off one does *not* keep its speed. Both jumps onto a wheel with posts stopped dead 493 to 496 cm out: 429 to a
post's middle, 29 its radius, 35 the body's. A model of that (`fly_onto`) follows both flights within 9 cm. As they
were, the first gets on at 76% of the moments of a turn, the other at 34%: it was aimed against the turn. Now (not played):
- `read_posts` finds the posts by lines down, and `disc_now` has them where they are at each look.
- On a wheel, `between_posts` goes out through a gap.
- For the next one, autowalk leaves where the two wheels are nearest and runs 20 degrees off its middle, the way it turns (`onto_aim`).
- It jumps up to a metre before the edge if a gap comes just right (`good_moment`), and steers for one in the air (`post_push`).
- Worked out over 30 moments of a turn: 29 or 30 land from wheel to wheel, 26 to 29 from the beam, by how old the look is (up to 33 ms).
The log has `wheel: N posts` and `in the air to a wheel with posts`.

**Played again 2026-12-29** (`logs/paintedaccess-wipeout-6.log`, before the fixes below): all three wheels crossed, then a fall
between the two bridges. None of the fixes has been played.

- Stuck on wheels 1 and 3: the character was at the game's walking pace (175 cm/s), left so by `SetGaitToRunningIfPossible` when
  sprint is let go of. At that pace the gap aimed for kept changing. Now autowalk sets `DesiredGait` back to running
  (`keep_running`, logged) and keeps the gap it chose.
- Wheel 1 to 2 and 2 to 3 fell short from 350 and 175 cm/s: it leaves for any wheel where the two are nearest.
- Landed on wheel 1 against a post, then came down through the floor. That the post pushed them through is a guess; such landings no longer count as good ones.
- A run up to a wheel with posts is judged 1.2 m before the edge (`break_off`): under 0.8 sure, it stops for another run, eight times at most.
- Bridge to bridge: backing up for the run-up counted as off the route, so it searched again seven times, and a new route
  arrived in mid-air. Now the run-up's length is allowed for, and no route changes during autowalk's jump.
- Guide, stood among wheel 3's posts for six turns: its beacon was aimed at the player's own feet. Now at the next step.
- The game turns the camera with the wheel; the mod doesn't.

**Played a third time 2026-12-29** (`logs/paintedaccess-wipeout-7.log`): autowalk did the whole course in one go, all wheels (five runs up
broken off on the second, two jumps to get onto it), bridges and platform, up to the still wheel. The jump there lands 4 m down, so the game rolled
the character on, in line with the hole, and they fell through to the lower disc. The search now counts the roll (`kRollFall`):
offline the jump goes 1.1 m to one side of the hole's middle. By hand from the lower disc, the ledge guard stopped the run at the edge, so the jump went from
standing; a full one wouldn't have reached either.

**Fourth log, 2026-12-29** (`logs/paintedaccess-wipeout-8.log`, the same build): two jumps from wheel 1 to 2 went wrong. Waiting among the posts,
autowalk ran in and out on the spot, and pressed with the run going the wrong way (327 and 341 cm/s): one stopped after 90 cm, back on the
wheel, the other was swept off sideways and fell. Now `gap_jump` stands still in the middle of the gap, runs straight out as it comes round, and
presses only with the run going outwards. Simulated from 48 starts, all land; not played.
Guide's beacon gave the way to push, allowing for the turn. To somebody standing still that was on the right for half a turn and more, on the
left for a ping or two, then jumped (replayed from the log). On a wheel it's now on the next wheel's middle, or the next step's landing.

**Finished 2026-12-29** (`logs/paintedaccess-wipeout-9.log`): autowalk did the rest from wheel 1 in one go, 27 s to the last Gestral. The
reward is an outfit for Gustave, then one for Lune after the question. The user answered 17 (choices 22, 8, 17, 13, 29), and the
Gestral said it can't count anyway. Untidy but landed: the last jump was pressed at heading 170 instead of -135 and came down on the planks
3.1 m from the planned landing ("landed short"). Its way to the take-off came in 56 degrees off the jump's line, and nothing checked that.
Now it goes back for a run-up in line with it (`approach_off`, everywhere; not played).

**After the wheels, simulated 2026-12-29** (the offline shapes, a hand port of autowalk's code, no replanning; not played):
- **Stepping off the third wheel**: the rim carries at 3.9 m/s and they run 3.5, so on one of two routes 14 to 34 of 288 went
  off the bridge's near corner. `step_off_aim` leans against the carry, 27 degrees at most: all 288 on both, at 30 frames a second.
  Leaning fully pressed them against posts in a third of the runs.
- **Between the bridges** (5.55 m edge to edge): always across at 640 cm/s or more, never at 600 (the logs' sprint jumps were
  pressed at 612 to 720), and only if the far edge is caught: 65 to 70 cm above the feet, in the game's range of 50 to 150.
- **Platform**: boarded and left from all 101 moments of its cycle tried, bar one that landed short.
- **Last jump**: always.
- All of these stand a press up to about 60 ms before the feet leave; the logs have about 33.

**Only play can settle** (the log has it: `carried by a`, `off a moving floor`, `platform`, `left narrow ground`, `fell at`):
- the steering between the wheels' posts (above)
- whether the two jumps at the limit are caught
- how loud the game's own wheel and platform sounds are next to the mod's

## Volleyball (built, not tried)

Talk to the starter Gestral (`BP_NPC_Gestral_VolleyBallStarter_C`, about (5947,-14482,1767)) and pick a Sakapatate. The
conversation explains the rules, and the mod reads it like any other. Nothing here has been seen in play. "Worked out"
is the balls flown offline with the game's own curve and splines (`sim_volley.py`, next to the scripts and
`bc_volley.py`, which prints them, in `assets/levels/gestralbeach/volley`).

| | Weakest | Normal | Strongest |
|---|---|---|---|
| A ball every | 2.0-3.5 s | 1.5-2.3 s | 1.4-1.9 s |
| Fireballs | none | 1 in 4 | 1 in 4 |
| Enemy raft | 5 | 10 | 20 |
| First win | UpgradeMaterial_Level3 | SkinLune_BikiniB | SkinSciel_BikiniB |

- **Health.** The player's raft has 5. A ball takes 1 and a fireball 2, from whichever raft it hits. Each raft has a lamp
  per point, so the numbers are on screen; nothing else shows them.
- **Start.** A countdown (`WBP_GestralRace_Timer_C`, the race's widget without its clock): 3, 2, 1, Go!. The first ball
  leaves one interval later. Character switching, free aim and capability 2 (its name isn't in the data) are off.
- **A ball** (`BP_GPE_BeachVolley_CanonBall_C`, a baby Gestral) waits 0.2 s, then takes 3 s along one of three splines,
  picked at random. `Timeline_Movement`'s position is its clock. Lanes (`SplineRef.RaffHitLocation`: 1 middle, 2 left,
  3 right) are as seen facing the enemy. Two or three balls can be in flight.
- **Where they land**, worked out: at the raft's front, 3.7 to 4.1 m from its middle, side lanes 3.0 to 3.8 m off. They
  come within a strike's height at 2.72 to 2.75 s and hit the raft at 2.84 to 2.86.
- **The strike** sweeps 0.22 to 0.61 s after the press, so press at about 2.12 to 2.63 s. It reaches 3.6 m ahead and
  0.6 m to each side, plus the ball's 0.5 m. From the raft's middle that hardly meets any ball: stand 1 to 3 m further
  forward, within about 1 m of the lane. It goes where the stick points, or with the stick at rest where the character
  faces, so after a step to the side push towards the enemy as you strike. The character stops for it, and the next one
  can only start 0.6 s after it ends.
- **A ball sent back** always hits the enemy, 0.5 s later. The other balls fly on.
- **You can't fall off.** Four invisible walls stand inside the raft's edge: 3.3 m ahead of its middle, 2.8 m behind,
  5.4 and 5.5 m to the sides. The zone below that loses the game is only reached once the raft is gone.
- **Results.** The defeat check wants a health of exactly 0. A fireball on the last point leaves -1, which counts as a win
  until the fall into the zone below makes it a defeat (expected, not seen). The "perfect victory" check looks at the
  enemy's raft instead of the player's, so a real win can't be perfect.
- **Camera.** One fixed camera per difficulty, behind the raft, within 2 degrees of facing the enemy.
- **Game sounds.** The launch and the sent-back cry have no direction. None was found on a ball in flight.

**What the mod does** (`src/ui/volley.cpp`, `src/core/volley.*`):
- Says both rafts' health at the start and whenever it changes, and reads the countdown.
- 0.25 s into each flight, when its lane shows: one sound (`ball.wav`, or `fireball.wav`), panned to the lane from where
  the player stands, by the fixed camera's right.
- Then four beats 0.35 s apart, each higher and louder, the last at 2.73 s as the ball comes into reach. Always the same,
  so the press can be learned: on the third beat. Balls are at least 1.4 s apart and the beats take 1.05 s, so two
  balls' beats never mix; the next ball's launch can fall among them.
- A beat rings (`ball_here.wav` instead of `ball_beat.wav`) where a strike straight ahead would meet the ball. It doesn't
  check which way the character faces. Against the whole strike worked out offline, it never rang where that misses.
- Panned to the middle but not ringing: too far back.
- With the strike range ping assist on, a ping when it's time to press, if the ball can be reached, and the strike turns
  to the ball, by the same 45 degree rule as for enemies.
- No edge sound, since there's no edge to fall from.

**Only play can settle** (logged as `[volley]`: each game, ball, strike, sent-back ball and landing, with the time and where
the player stood):
- whether the events arrive (`ShootProjectile`; every 200 ms the balls are looked for anyway)
- whether the press times hold, and how long a strike keeps the character still
- whether the beats stand out over the game's music, and whether the launch sound among them confuses
- whether the capsule is 88 cm half-height here, as the reach assumes

## Climb

**The wall.** 38 `BP_Holds`: three columns about 295 cm apart, 12 rows about 390 cm apart, z 1742 to 5950, and one more hold
above the middle column (6239), the only way off. Any of the three bottom holds is a way on. Every row is linked sideways
all along, so the lane can be changed anywhere below the top. (The right column has two holds in the same place in its
second row, with the same links bar one.)

**Nothing starts it, and nobody is at the foot.** The Gestral, Grandis, is at the top (-5132,-1364,6488). Talking to them
gives SkinMaelle_Bikini, the first time only. No timer.

**The boulders** (`BP_GPE_FallingBoulderManager`) fall from the moment the climb's data layer loads:
- Each second to 2.2 s, in two lanes 80% of the time, else in one. The way the script picks them isn't even: worked out,
  the left and middle lanes each get one in 73% of the drops, and the right lane in 33%.
- Each runs down a fixed path (`BP_GPE_Spline_FallingBoulder`), one per column, within 20 cm of its holds across. Its place
  comes from a curve over 5 s, played at 1.2 to 1.7 times the speed, so 2.9 to 4.2 s in all. It rolls over the edge first,
  then speeds up: 9-12 m/s at the row below the top, 24-34 half way, 44-62 at the bottom. From being dropped it takes
  1.4-1.9 s to get to the row below the top, 2.5-3.6 s half way, 2.9-4.1 s to the bottom.
- The trigger is a sphere of 51 cm, on a path about 1 m out from the holds. The next lane's never reaches the climber on
  a hold. It's past a body in under 0.15 s low down.
- Warnings: only the boulder itself, burning, a sound where it's dropped as it starts, and one where it bursts at the foot.
- A hit plays two sounds, bursts the boulder and calls `StopClimbing`: the climber drops to the ground straight below. The
  script deals no damage and moves the player nowhere. On the ground a hit does nothing more than the sounds.
- There's no safe hold in a lane while climbing. But `BP_GPE_FallingBoulder_EndZone` spans z 6122 to 6390 over all three
  lanes: the climber enters it on the way to the top hold (worked out). It bursts every boulder and stops the drops; none
  of the climb's own scripts starts them again.
- A move from hold to hold lasts as long as its animation says (`TimeToPerformMoveFromAnimation`), which wasn't read.

**The mod** (`core/boulders`, `ui/boulders.cpp`): on this wall each lane beside the climber or theirs has a tone from its
side while a boulder is above in it. It falls an octave every 2 s and is at its lowest as the boulder arrives; then a thump
as it goes past. A silent lane has none above. The climber's own lane is louder. When it gets there comes from the boulder's
own timeline and the game's curve. "Knocked off." is said after a hit. The holds' ways on are said as on any wall.

**Autowalk leaves this wall to the player.** Climbing walls are only linked when there's a single way through, and this one
forks at every row. Climbing it would mean timing each move, and how long one takes to start isn't known yet.

**Only play can settle** (the log's `[boulders]` lines have it):
- whether the tones match what falls: each `past in lane` line gives the boulder's place by its time and by where it is
- whether the drop event is seen (`looked for boulders without the game's word of any` if not)
- whether three tones at once are clear with the holds' sounds and words, and with the game's own sounds
- how long a move takes, and so how much warning is needed

## Race

Read from the scripts and level data; nothing tried in the game. Built 2026-12-24.

**How it goes.** All of it is `BP_GPE_GestralRaceManager_C`. The starter (9626 -19110 1678) tells the medals' times, then:

1. `PrepareRace` turns the autosave off and puts the player at spawn point RaceStart (7914 -25021 1488).
2. `StartRace` puts `WBP_GestralRace_Timer_C` on the exploration HUD (`RaceWidget`; volleyball uses the same class) and
   locks movement and camera. 3, 2, 1, "Go!", 0.73 s each. `CurrentCountdownValue` counts them.
3. `OnCountdownFinished`, about 2.5 s after the countdown began: the lock ends, `IsTimerStarted`. `TimerElapsedTime` counts, and the
   time shows at the top middle until the end. The medals' times don't.
4. Over the line: `HasFinishedRace`, `RaceMedal` (0 none, 1 bronze, 2 silver, 3 gold), the timer goes, and the starter talks:
   the time, the medal and the reward. The dialogue reading has all that.
5. In the water (`BP_GPE_GestralRace_DeadZone_C`, everything below 1170): the player is put at RaceFail, by the starter, and
   `OnRaceCanceled` ends the race. There's no way back onto the course but to ask again. Nothing else that ends a race
   was found.

Gold within 38 s, silver 41, bronze 45 (`DT_GestralRace_RewardTimes`; exactly on the time still counts). A medal also gives the
lower ones not yet won. Rewards SkinVerso_BikiniB, UpgradeMaterial_Level3 and 4.

**The course**, about 140 m, no higher than a mantle or a jump that catches a ledge anywhere:

- 40 m of rocks, a mantle, then platforms from 1724 up to 2948 by jumps and mantles.
- Three wheels (`BP_RotatingMesh_C`, 5415 -33204, 5966 -34220, 4869 -34667), 20 degrees a second, floor 2775. They stand with
  their posts down, so nothing is in the way on top.
- Planks to a climbing wall got on in the middle (4484 -35656 2725), with a top each side: right after 2 moves (3345), left after
  3 (3735).
- A sprint jump of 3 m, then the finish: `BP_GPE_GestralRace_FinishLine_C`, a box 7.2 m wide centred on 4210 -37118 3120, deck at 3357, under a gate
  of sails.

**Ways through**, from the offline copy (`assets/levels/gestralbeach/race`, `WHEELS=0 MOVING=1 ./sim.exe route whole.txt`) and `pace.py`. The
pace of ledges and of getting off the wall is guessed, so good to a few seconds:

| Way | Time |
|---|---|
| The planner's route at a run | 51 s, no medal |
| The same, sprinted where there's room | 38 s, gold only just |
| First platform left instead of right | 38.5 s |
| Outer platforms on the right (7300 -30800 2087) | 39 s |
| Far left platform (4962 -31246 2416) | 58 s: a dead end, back again |

There's no real shortcut before the wall. There the right side leads straight to the finish. The left top is a higher deck whose
end is about 3 m short of the finish deck and 4 m above it. By the shapes that can be jumped, but the planner didn't take it.

**What the mod does** (`src/core/race.h`, `src/ui/race.cpp`, and in `nav_route.cpp` only while a race is on):

- The countdown is spoken as shown. "Too late for gold" and so on as each time goes by. Where am I says the time first.
  "Race cancelled" for the water, and guide or autowalk ends. Nothing at the finish: the starter says it.
- "Finish line" is in the scanner, up to 250 m off, since it's 188 m from the starter. It isn't called out of reach before a race.
- Guide and autowalk can be started during the countdown, and a guide already on plans again from the start. Autowalk
  waits for "Go!".
- The first search takes 724,000 traces, some 20 s of standing at the start. So the course is mapped ahead while the race is in the level,
  at 2 ms in 10, by turns with the survey; about a minute (a guess). After it a search takes 2,600 to 26,000 traces, about a second.
- Autowalk sprints on walking legs while the way ahead is straight within 25 degrees, and slows before turns, climbs and jumps other than sprint jumps (94
  of the route's 102 m walked). It doesn't stop after a landing where the way goes straight on.
- Guide names moves earlier the faster the player goes, beeps more often, and leaves out the distance every 10 m.
- The wall is two climbs, one an arm (`single_path_climbs`).

**To look for in the log:** `race: course mapped in`, `race: countdown`, `a race begins`, `sprint_jump: jump pressed`, `race: finished at`.

## Tower

Data layer DL_GestralOnlyUp. From the scripts, the level and an offline copy (2026-12-24); nothing here has been played.

- From the Gestral at the bottom (z 2199) to the one at the top (z 29275), 270 m up but only 65 m away on the flat.
- 4 ropes (usable from both ends from the start), 6 grapples and 3 climbing walls of 15 holds in all. No moving platforms,
  short jumpers or checkpoints. Saving is forbidden in two zones.
- The bottom Gestral only talks and starts nothing. The top one gives SkinMonoco_Bikini the first time they're spoken to:
  no timer, nothing to have done first. About a dozen more stand near the top (z 28140) and say a line each.
- **Falls.** The fall detector's kill switch is off in every level in the player's log, so a long fall doesn't kill: the
  player lands on whatever is below. The sea's BP_DeadZone covers the whole foot of the tower up to z 1170 and its spawn
  point is the tower's start, so only a fall past everything costs the whole climb.
- **Route.** Found from bottom to top in one search: about 17,400 of the 120,000 places allowed, 737,000 traces. That may
  take a quarter of a minute or more of play at 6 ms a frame (a guess); after 15 s guide sets off on the part it has and
  searches on. The way is about 34 jumps, 17 sprint jumps, 22 climbs onto ledges, 3 grapples, 3 walls and 4 ropes.
  A survey from the start reaches both ends of every rope, grapple and wall (23,200 places of 60,000).
- What the planner lacked, now tried only when nothing else goes on: a landing too short to stop on with something solid
  behind it (z 6850), a ledge grabbed higher up the arc because something sticks out at its foot (z 14820), and a narrow ledge
  a run would go over, reached by a jump that only just gets there (z 24430).
- The map took a column looked at far apart in height as known in between; it now keeps the heights apart.
- Said: a fall of 5 m or more that isn't a drop guide has named, "Fell 24 metres". The scanner gives the height to either
  Gestral ("270 metres up"), which is how far there is to go.
- The offline copy is in assets/levels/gestralbeach/tower (sim.cpp, legs.txt, box.py). The lowered portcullises
  that bridge z 25500 have collision that cook.py first misread as a speck.
