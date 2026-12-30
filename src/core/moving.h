// Floors that move: wheels that turn under the player, and platforms that go to and fro. Pure geometry, for
// the map (where such a floor is), autowalk and guide (which way to push so as to leave it at the right place),
// and the balance tone (how far off the middle of a narrow strip the player stands).
#pragma once

#include <array>
#include <functional>
#include <optional>
#include <vector>

#include "core/navgrid.h"

namespace e33::core {

// A flat ring turning about its middle: a wheel. Its floor stays where it is while what stands on it goes round.
struct Disc {
    P3 centre;                    // z: the floor's height
    double inner = 0, outer = 0;  // no floor nearer the middle than `inner`
    double rate = 0;              // degrees a second; positive turns right (clockwise from above)
    // Posts standing on it in an even ring, too high to jump, turning with it: how far out their middles are, half
    // their width, how many (0: none), and the angle of one of them now (degrees, from +x towards +y).
    struct Posts {
        double out = 0, radius = 0;
        int count = 0;
        double at = 0;
    } posts;
};
// The floor's height at (x, y), at least `inset` from both edges; nothing off it.
std::optional<double> floor_at(const Disc& d, double x, double y, double inset = 0);
// Where a point of the floor is `seconds` later.
P3 carried(const Disc& d, const P3& p, double seconds);

// Crossing a wheel to leave it at `exit`, a place that doesn't turn: the way to push. The wheel carries the
// player round meanwhile, so they walk straight, over the wheel, to the spot of it that will be at the exit
// when they get there. So posts that turn with the wheel stay where they are on that walk. Goes round the hole.
struct DiscWalk {
    P3 aim;              // push towards this now
    double seconds = 0;  // until at the exit
};
// `gap`: the gap between posts it's going for, kept from look to look by the caller (-1: none yet). Chosen afresh each
// time, a slow walk never got to one: the exit fell behind as fast as they walked (2026-12-29).
DiscWalk disc_walk(const Disc& d, const P3& feet, const P3& exit, double speed, int* gap = nullptr);

// Stepping off a wheel towards `to`, which stands still: pushes partly against the carry, which goes faster at the rim
// than they run. All of it would press them against the posts.
P3 step_off_aim(const Disc& d, const P3& feet, const P3& to, double speed);

// Among a wheel's posts, for a jump to the next wheel: stands in the middle of the gap until that comes round to face
// `next`, the other's middle, then runs straight out and jumps. Before, it ran in and out on the spot while it waited,
// pressed with the run going the wrong way, and was swept off by a post (2026-12-29).
struct GapJump {
    P3 aim;              // push towards this, unless `still`
    bool still = false;
    bool press = false;  // jump now
};
// vx, vy: their own running, without the carry. `running`: the run out has begun; kept from look to look by the caller.
GapJump gap_jump(const Disc& d, const P3& feet, double vx, double vy, const P3& next, bool& running);
// Whether they're among the posts, where gap_jump takes over from disc_walk.
bool among_posts(const Disc& d, const P3& feet);

// The ring of posts from what stands high at angles evenly spaced all the way round: how many, half their width in
// degrees, and one's middle. Nothing (count 0) unless they're alike and evenly spaced.
struct PostRing {
    int count = 0;
    double half = 0, at = 0;
};
PostRing post_ring(const std::vector<bool>& high);

// ---- Jumping onto a wheel with posts ----
// Wipeout's stand 1.84 m high with 1.1 m between, and pass at 3.7 m a second. A jump doesn't keep the turning of the
// floor it left (measured 2026-12-29), so the body has to meet a gap.

struct Flight {
    P3 at;                         // the feet
    double vx = 0, vy = 0, vz = 0;
    double hold = 0;               // seconds the jump still rises without gravity
};
struct AirRules {
    double gravity = 2450, accel = 600, top_speed = 720, body = 35;
};
// What comes of a flight pushed one way all the way: whether it comes down on the wheel's floor, and how far out.
struct WheelLanding {
    bool on = false;
    double out = 0;
    bool touched = false;  // a post, on the way
};
WheelLanding fly_onto(const Disc& d, Flight f, double push_x, double push_y, const AirRules& r);
// The way to push now to come down on the floor, tried 60 ms of turning early and late too. `sure`: 0 none of them
// lands .. 1 all land well in. x, y: a unit push, or none.
struct PostPush {
    double x = 0, y = 0, sure = 0;
};
PostPush post_push(const Disc& d, const Flight& f, const AirRules& r);
constexpr double kSurePress = 0.8;  // sure enough to jump: worked out, all such jumps land, and nearly half the runs have one
// How sure a jump pressed now is: it leaves the ground `wait` seconds on, `carry` being how the floor moves the feet.
double press_sure(const Disc& d, Flight f, double carry_x, double carry_y, double wait, const AirRules& r);
// The surest it gets in the next `within` seconds of the run: whether to go on to the edge, or stop and run up again.
double coming_sure(const Disc& d, const Flight& f, double carry_x, double carry_y, double wait, double within, const AirRules& r);
// Where to run for the jump onto it: past its middle on the side turning away, so its posts come less across the way.
P3 onto_aim(const Disc& d, const P3& from);

// A wheel's floor from sampled heights: heights[i] is what's met at radius (i + 1) * step, one entry per angle
// (nothing where there's no floor). Things standing on it at some angles don't matter. Nothing if no ring is
// mostly at one height.
std::optional<Disc> disc_shape(const std::vector<std::vector<std::optional<double>>>& heights, double step);

// A flat four-sided floor: its middle, and from there to the middles of two sides next to each other.
struct Slab {
    P3 centre, u, v;
};
std::optional<double> floor_at(const Slab& s, double x, double y, double inset = 0);
Slab moved(const Slab& s, const P3& by);
// The spot of it nearest to p (flat), at the floor's height.
P3 nearest(const Slab& s, const P3& p);

// ---- Running straight ----

// The way to push (radians, from +x towards +y) for a body already moving at (vx, vy) to come to `aim`: as far past
// the straight way as its movement is off it, so it comes back onto the line instead of drifting beside it.
double push_to(const P3& feet, double vx, double vy, const P3& aim);

// Backing up for a jump's run-up: far enough? `behind` cm behind the take-off and `aside` beside the jump's line, `off`
// from the run-up's start. A short run-up is held to half its length: 30 cm of slack was all of it.
bool run_up_reached(double behind, double aside, double off, double runup);

// Moving away from where the jump goes: a press now jumps the wrong way.
bool moving_away(double vx, double vy, double ux, double uy);

// The game's dead zone works on each axis by itself: of a push 8 degrees beside straight ahead, the sideways part is
// lost whole. What to push so that the character goes the way (x, y) points, as fast as a push that long straight
// ahead goes. `dead`: the game's setting, 0..1.
struct Push {
    double x = 0, y = 0;
};
Push through_dead_zone(double x, double y, double dead);
// The pace the game is set to, walking or running: it changes with Toggle Walk, and by itself when sprint is let go of at
// a slow moment. Nothing on the screen says so but the slower character.
class PaceWatch {
public:
    // `gait`: the pace wanted now, 0 walking, 1 running, 2 sprinting. Sprinting is the player's own hold, so it says nothing;
    // what counts is the pace it leaves behind, which can be either. `quiet`: not the time to say it (autowalk sets the pace itself, a scene, a menu);
    // what differs by the end of that is said then. True for walking, false for running, when there's something to say.
    std::optional<bool> frame(int gait, bool quiet, uint64_t now_ms);
    void reset() { known_ = false; since_ = 0; }  // another character: its pace is where we start from

private:
    static constexpr uint64_t kSettle = 300;  // only for a character just come into: a change after that is said at once
    bool known_ = false, said_ = false;
    uint64_t since_ = 0;
};

// What the game makes of a stick at (x, y): each axis by itself, nothing within `dead` of its middle. And the stick
// that leaves it with (x, y).
Push after_dead_zone(double x, double y, double dead);
Push before_dead_zone(double x, double y, double dead);

// Where to walk on a narrow strip whose middle is (dx, dy) from the feet, on the way to `aim`: back to the middle
// over the next metre and a half. `aim` itself when it's near, or when the strip doesn't lead to it.
P3 along_middle(const P3& feet, double dx, double dy, const P3& aim);

// ---- Narrow ground ----

constexpr size_t kRing = 16;  // directions looked in, from +x round towards +y

// On ground with a drop on both sides: the way across it, in radians (0..pi), from where the ground is
// missing round the player. Nothing if there's ground on one side or the other, or if it goes on nowhere.
std::optional<double> across_narrow(const std::array<bool, kRing>& missing);

// How far to turn in from straight along, in radians, for someone held near the side of a narrow strip: nothing until
// 15 cm from it, 6 degrees at it. Along by our own measure, a degree or two off, still leads over in the end.
double lean_in(double off, double width);

// `across` put right by the strip itself: its middle moves `shift` cm along `across` over `along` cm the way a quarter
// turn on from it. The ring alone is 3 degrees off on average and up to 8, enough to creep off a beam (2026-12-29).
double true_across(double across, double shift, double along);

// Turning from one narrow strip onto another: whether the corner is near enough. `a` is where the leg to it began.
// The usual 75 cm cuts 53 cm inside a right angle, and two 70 cm beams reach 49 there (2026-12-29).
bool narrow_corner_reached(const P3& feet, const P3& a, const P3& corner);

// Along the way across, from `from` to `to` (cm from the feet, `from` < `to`), there's floor. How far off the
// middle the feet are: -1 at the `from` edge, 0 centred, 1 at the `to` edge.
double off_middle(double from, double to);

// The middle of the strip that holds under `at`, looked for along the unit way (ax, ay) across it; nothing if there's
// no floor near, or it's wider than 130 cm. holds(x, y, z): the height to stand at there, near z, if there is one.
using Holds = std::function<std::optional<double>(double, double, double)>;
std::optional<P3> strip_middle(const P3& at, double ax, double ay, const Holds& holds);

// Where the route turns at walking point i from one narrow strip onto another: the place where their middles cross, which
// is where to turn. The route's own point is a map square's centre, up to 35 cm off. Nothing if it isn't such a corner.
std::optional<P3> strip_corner(const std::vector<Waypoint>& route, size_t i, const Holds& holds);

// The balance tone for that: silent near the middle, then louder and higher towards the edge.
struct Balance {
    float gain = 0, pitch = 1;
};
Balance balance_tone(double off);

// Walking along narrow ground at a slant: whether the side they drift to is so near that the push to it has to go.
// off as above; `slant` the walk's angle off along it (radians), positive to the side where off is; speed in cm/s.
bool side_near(double off, double width, double slant, double speed);

}  // namespace e33::core
