// Height lost by a fall. Someone who sees knows at once how far down they've landed; without sight a slip off a
// tower (Gestral Beach's is 270 m, with ledges to land on all the way) sounds like any other landing.
#pragma once

#include <optional>

#include "core/navgrid.h"

namespace e33::core {

struct Landing {
    P3 from;    // where the feet left the ground
    P3 last;    // where they were just before, still in the air
    P3 at;      // where they are now
    std::optional<P3> planned;  // where the route's drop was to land, if it's on one
};

// The game put the player somewhere else: no fall moves this far at once, and none goes up.
bool moved_by_game(const P3& last, const P3& now);

// A fall as it goes, frame by frame. The game may take the player out of the sea while they're still falling: what comes
// after that is another fall, or the way down would count from where the first one began.
struct FallTrack {
    P3 from, last;
    void start(const P3& at) { from = last = at; }
    void go(const P3& at) {
        if (moved_by_game(last, at)) from = at;
        last = at;
    }
};

// Centimetres lost, or 0 if there's nothing to say: a short drop, one guide has just named, or a landing the game
// chose.
double height_lost(const Landing& l);

}  // namespace e33::core
