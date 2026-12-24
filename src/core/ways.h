// The ways on from where the player stands: the paths a sighted player sees leading off. Worked out from
// a short survey of the ground round the player (Planner, PlanRequest::survey and ground_only).
//
// The ground is sorted by how far it is to walk, in slices a metre deep, and followed outwards. Where a
// slice falls into pieces that stay apart, the way divides: a corridor in two (ahead and behind), a fork in
// three or more. Pieces that soon meet again went round a pillar, and ones that soon end are niches and
// corners of a room; neither counts. A room is followed to its far exits, as far as they're in sight.
// See docs/navigation.md, "Ways on".
#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "core/navgrid.h"

namespace e33::core {

struct WaySettings {
    double range = 35;     // metres of walking surveyed
    double see = 25;       // a division further off than this isn't looked at
    double depth = 6;      // a way goes on at least this far past where it parts from the others
    double rejoin = 10;    // two that meet again within this are one (a pillar between them)
};

struct Way {
    P3 mouth;              // its narrowest place soon after it parts from the others
    double distance = 0;   // to walk to the mouth, metres
    double width = 0;      // there, metres
    double rise = 0;       // cm, from the player to 5 m past the mouth
    double length = 0;     // how far it was followed from the player, metres (WaySettings::range: further)
    double drop = 0;       // cm, if the way there goes down a ledge: the biggest one before the mouth
    // Its ground for 6 m past the mouth, and how many metres past it: walked before, a crouch box.
    struct Ground {
        P3 at;
        int past = 0;
    };
    std::vector<Ground> ground;
};

// `visible`: whether the player sees a spot on the ground. The player's own spot is the survey's start.
std::vector<Way> find_ways(const std::vector<Planner::Spot>& spots, const std::vector<std::pair<int, int>>& joined, const WaySettings& s,
                           const std::function<bool(const P3&)>& visible);

// When the player has reached a fork: three or more ways, the third nearest within `kReach` metres. True
// once for each; the same one again only after the player has been `kAway` cm from it.
class ForkWatch {
public:
    bool reached(const P3& feet, const std::vector<Way>& ways);
    void reset() { told_.clear(); }

    static constexpr double kReach = 20, kNear = 1500, kAway = 2500;

private:
    std::vector<P3> told_;
};

// A way as "where am I" says it: "left, narrow, going up, walked". `direction` is the word for its bearing.
struct WayWords {
    std::string_view direction;
    bool low = false;        // the game crouches the player there
    bool walked = false;     // the player has been there this visit
    bool came_from = false;  // and just now
};
std::string describe_way(const Way& w, const WayWords& words);

}  // namespace e33::core
