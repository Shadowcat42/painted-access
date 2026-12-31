// Where the player hasn't been yet: the ground of a level in squares of 15 m, each piece of ground in one walked in or
// not. Kept for a level and a save: where the player walked (a point for each 5 m square) and the unexplored spots found
// so far. What's round the walked ground comes from the mod's surveys (Planner), with a ready-made map or without.
// See docs/navigation.md, "Not explored yet".
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "core/navgrid.h"

namespace e33::core {

class Explored {
public:
    static constexpr double kStep = 500;     // walked ground is kept this finely
    static constexpr double kArea = 1500;    // the squares ground is sorted into
    static constexpr double kSee = 3500;     // ground this far to walk from walked ground counts as seen
    static constexpr double kCross = 300;    // what a jump, drop, climb or rope counts as on the way
    static constexpr double kSmall = 18;     // m2: a smaller piece of ground in a square isn't one to go to
    static constexpr double kNook = 1200;    // a way that ends within this has been seen to its end
    static constexpr double kExit = 1200;    // ground this close to a way out of the level isn't one to go to
    static constexpr double kHide = 3000;    // ground this close to a hidden spot isn't either

    struct Spot {
        P3 at;
        bool hidden = false;  // by the player
        std::string thing;    // what shuts the way there (nav::lasting_id_of), or empty: open ground
    };

    // The player is walking here. True if that's new, or a spot has been got to.
    bool walk(const P3& feet);
    bool walked_near(const P3& p, double range) const;
    const std::vector<P3>& walked() const { return walked_; }
    const std::vector<Spot>& spots() const { return spots_; }

    // Something that shuts a way, seen; or gone.
    bool add_thing(const std::string& id, const P3& at);
    bool remove_thing(const std::string& id);
    bool has(const P3& at) const;            // a spot is there still, hidden or not
    std::optional<bool> hide(const P3& at);  // the spot there, or no longer: which it is now; nullopt: none there

    // Works the spots out again from a survey's ground. `range`: how far from its start the survey went, cm flat, and
    // `cost` to walk: ground near either goes on for all it knows. 10-100 ms for a big one: run it on a copy, on another
    // thread, and take() the copy after.
    struct Look {
        std::vector<Planner::Ground> ground;
        P3 start;
        double range = 1e18, cost = 1e18;
        double cell = 50;
        std::vector<P3> exits;
    };
    void look(const Look& l);
    // The nearest spot worth a look from where it is itself: the short look that found it saw only the start of it, and may not
    // come back. Within `range` of `from`; each once, and again when some 20 m more have been walked near it.
    std::optional<P3> to_check(const P3& from, double range);
    // The spots of a copy that has looked, with what has happened here meanwhile. True if they're different.
    bool take(const Explored& looked);

    std::string text() const;
    // nullopt: not a file of this version.
    static std::optional<Explored> parse(std::string_view text);

private:
    static uint64_t key(const P3& p);
    std::vector<P3> walked_;
    std::unordered_map<uint64_t, int> squares_;
    std::vector<Spot> spots_;
    std::unordered_map<uint64_t, size_t> checked_;  // by where the spot is: the points walked near it then; not kept in the file
};

// Whether the save being played has begun again since the record of it was made: a new game (the play time starts from
// nothing) or a new game plus (another game finished).
struct Playthrough {
    double played = 0;  // seconds
    int finished = 0;
    bool begun_again(const Playthrough& now) const { return now.finished > finished || (now.played < 900 && played > now.played + 300); }
    std::string text() const;
    static std::optional<Playthrough> parse(std::string_view text);
};

}  // namespace e33::core
