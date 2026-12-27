// Floors that move: wheels that turn under the player, and platforms that go to and fro. Pure geometry, for
// the map (where such a floor is), autowalk and guide (which way to push so as to leave it at the right place),
// and the balance tone (how far off the middle of a narrow strip the player stands).
#pragma once

#include <array>
#include <optional>
#include <vector>

#include "core/navgrid.h"

namespace e33::core {

// A flat ring turning about its middle: a wheel. Its floor stays where it is while what stands on it goes round.
struct Disc {
    P3 centre;                    // z: the floor's height
    double inner = 0, outer = 0;  // no floor nearer the middle than `inner`
    double rate = 0;              // degrees a second; positive turns right (clockwise from above)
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
DiscWalk disc_walk(const Disc& d, const P3& feet, const P3& exit, double speed);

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

// The game's dead zone works on each axis by itself: of a push 8 degrees beside straight ahead, the sideways part is
// lost whole. What to push so that the character goes the way (x, y) points, as fast as a push that long straight
// ahead goes. `dead`: the game's setting, 0..1.
struct Push {
    double x = 0, y = 0;
};
Push through_dead_zone(double x, double y, double dead);

// Where to walk on a narrow strip whose middle is (dx, dy) from the feet, on the way to `aim`: back to the middle
// over the next metre and a half. `aim` itself when it's near, or when the strip doesn't lead to it.
P3 along_middle(const P3& feet, double dx, double dy, const P3& aim);

// ---- Narrow ground ----

constexpr size_t kRing = 16;  // directions looked in, from +x round towards +y

// On ground with a drop on both sides: the way across it, in radians (0..pi), from where the ground is
// missing round the player. Nothing if there's ground on one side or the other, or if it goes on nowhere.
std::optional<double> across_narrow(const std::array<bool, kRing>& missing);

// Along the way across, from `from` to `to` (cm from the feet, `from` < `to`), there's floor. How far off the
// middle the feet are: -1 at the `from` edge, 0 centred, 1 at the `to` edge.
double off_middle(double from, double to);

// The balance tone for that: silent near the middle, then louder and higher towards the edge.
struct Balance {
    float gain = 0, pitch = 1;
};
Balance balance_tone(double off);

}  // namespace e33::core
