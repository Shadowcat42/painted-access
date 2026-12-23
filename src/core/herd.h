// Herding a Pétank: it runs between fixed points, and from each picks the linked one most directly
// away from the player (BP_FleePoint.FindNextFleePoint). Which way it has to go to reach its base,
// and where to stand so that it does. See docs/navigation.md, "Pétanks".
#pragma once

#include <optional>
#include <vector>

#include "core/navgrid.h"

namespace e33::core {

struct HerdPoint {
    P3 at;
    std::vector<int> links;  // indices of the points it can run to from here
    bool end = false;        // on its base: it stays, and touching it starts the fight
};

// The point it runs to from `cur` with the player at `player`; -1 if it stays (the end, or no links).
int herd_next(const std::vector<HerdPoint>& points, int cur, const P3& player);

// The first point on the shortest way from `cur` to the end; -1 if already there or there's no way.
int herd_way(const std::vector<HerdPoint>& points, int cur);

// How surely it runs to `want` with the player at `player`: 0 or less, it goes elsewhere; the more,
// the further the player can be off the ideal line (2 when there's nowhere else to go).
double herd_margin(const std::vector<HerdPoint>& points, int cur, int want, const P3& player);

// Spots `distance` round `cur` that send it to `want`, the surest first.
struct HerdSpot {
    P3 at;
    double margin = 0;
};
std::vector<HerdSpot> herd_spots(const std::vector<HerdPoint>& points, int cur, int want, double distance);

}  // namespace e33::core
